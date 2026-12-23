// ponte360: celular Android (AOA) como controle. Somente kernel 17559 retail.
// Derivado de hiddriver360 (EinTim23), licenca GPLv3.
#include <xtl.h>
#include <xkelib.h>
#include <stdio.h>
#include "Detours.h"
#include "usb.h"
static uint16_t sw(uint16_t v){ return (v>>8)|(v<<8); }
#define swap_endianness_16 sw
struct UsbTrb {
	DWORD endpoint;
	DWORD callback;
	DWORD savedEndpoint;
	BYTE  padding[4];
	BYTE  flags;
	BYTE  controllerIndex;   // written by UsbdQueueAsyncTransfer
	BYTE  pad2;
	BYTE  endpointIndex;     // written by UsbdQueueAsyncTransfer
	void* buffer;
	DWORD length;
};

struct UsbPacket {
	BYTE  bmRequestType;
	BYTE  bRequest;
	WORD  wValue;
	WORD  wIndex;
	WORD  wLength;
};

struct UsbControlTrb {
	UsbTrb          trb;          
	BYTE            pad[4];       
	UsbPacket  packet;  
};

struct deviceHandle;
struct __declspec(align(2)) HidControllerExtension
{
	deviceHandle* deviceHandle;
	UsbTrb interruptTrb;
	BYTE interfaceNumber;
	BYTE gap20[3];
	UsbControlTrb controlTrb;
	BYTE gap4C[4];
	DWORD cleanupHandler;
	BYTE gap54[24];
	DWORD queue;
	BYTE alwaysOne;
	BYTE alwaysOneTwo;
	BYTE unknownFlag;
	BYTE alwaysZero;
	BYTE cleanupDone;
	BYTE initTransferPending;
	BYTE alwaysZeroTwo;
	unsigned __int8 deviceType;
	BYTE alwaysZeroThree;
	BYTE alwaysZeroFour;
};

struct deviceHandle {
	HidControllerExtension* driver;
};

typedef struct _XINPUT_CAPABILITIESEX
{
	BYTE                                Type;
	BYTE                                SubType;
	WORD                                Flags;
	XINPUT_GAMEPAD                      Gamepad;
	XINPUT_VIBRATION                    Vibration;
	DWORD unk1;
	DWORD unk2;
	DWORD unk3;
} XINPUT_CAPABILITIES_EX, * PXINPUT_CAPABILITIES_EX;

enum InitState
{
	INIT_SET_CONFIGURATION,
	INIT_GET_REPORT_DESCRIPTOR,
	INIT_DONE,
	INIT_FAILED
};

InitState g_InitState;
#define USB_ENDPOINT_TYPE_CONTROL     0x00
#define USB_ENDPOINT_TYPE_ISOCHRONOUS 0x01
#define USB_ENDPOINT_TYPE_BULK        0x02
#define USB_ENDPOINT_TYPE_INTERRUPT   0x03
#define USB_DIRECTION_IN  1
#define USB_DIRECTION_OUT 0

typedef usb_device_descriptor* (*usb_device_descriptor_func_t)(deviceHandle* handle);
typedef usb_interface_descriptor* (*usb_interface_descriptor_func_t)(deviceHandle* handle);
typedef int(*usb_add_device_complete_func_t)(deviceHandle* handle, int status_code);
typedef int(*usb_get_device_speed_func_t)(deviceHandle* handle);
typedef int(*usb_queue_async_transfer_func_t)(deviceHandle* handle, void* endpoint);
typedef NTSTATUS(*usb_queue_close_endpoint_func_t)(deviceHandle* handle, void* endpoint);
typedef NTSTATUS(*usb_remove_device_complete_func_t)(deviceHandle* handle);
typedef NTSTATUS(*usb_close_default_endpoint_func_t)(deviceHandle* handle, DWORD* endpoint);
typedef NTSTATUS(*usb_open_default_endpoint_func_t)(deviceHandle* handle, DWORD* endpoint);
typedef NTSTATUS(*usb_open_endpoint_func_t)(deviceHandle* handle, int transfertype, int endpointAddress, int maxPacketLength, int interval, DWORD* endpoint);
typedef usb_endpoint_descriptor* (*usb_endpoint_descriptor_func_t)(deviceHandle* handle, int index, int transfertype, int direction);
typedef int(*xam_user_bind_device_callback_func_t)(unsigned int controllerId, unsigned int context, unsigned __int8 category, bool disconnect, unsigned __int8* userIndex);

static usb_device_descriptor_func_t UsbdGetDeviceDescriptor;
static usb_interface_descriptor_func_t UsbdGetInterfaceDescriptor;
static usb_endpoint_descriptor_func_t UsbdGetEndpointDescriptor;
static usb_add_device_complete_func_t UsbdAddDeviceComplete;
static usb_open_default_endpoint_func_t UsbdOpenDefaultEndpoint;
static usb_open_endpoint_func_t UsbdOpenEndpoint;
static usb_queue_async_transfer_func_t UsbdQueueAsyncTransfer;
static xam_user_bind_device_callback_func_t XamUserBindDeviceCallback;
static Detour DAdd, DRem, DSet, DCaps, DRead;
void SendControlRequest(
	deviceHandle* deviceHandle,
	UsbControlTrb* controlTrb,
	uint8_t bmRequestType,
	uint8_t bRequest,
	uint16_t wValue,
	uint16_t wIndex,
	uint16_t wLength,
	void* data,
	DWORD completionCallback) {
	controlTrb->packet.bmRequestType = bmRequestType;
	controlTrb->packet.bRequest = bRequest;
	controlTrb->packet.wValue = swap_endianness_16(wValue);
	controlTrb->packet.wIndex = swap_endianness_16(wIndex);
	controlTrb->packet.wLength = swap_endianness_16(wLength);
	controlTrb->trb.buffer = data;
	controlTrb->trb.length = wLength;
	controlTrb->trb.flags = 1;
	controlTrb->trb.callback = completionCallback;
	controlTrb->trb.savedEndpoint = controlTrb->trb.endpoint;
	UsbdQueueAsyncTransfer(deviceHandle, controlTrb);
}

void SendInterruptRequest(
	deviceHandle* deviceHandle,
	UsbTrb* interruptTrb,
	void* data,
	uint32_t length,
	DWORD completionCallback) {
	interruptTrb->buffer = data;
	interruptTrb->length = length;
	interruptTrb->flags = 1;
	interruptTrb->callback = completionCallback;
	interruptTrb->savedEndpoint = interruptTrb->endpoint;
	UsbdQueueAsyncTransfer(deviceHandle, interruptTrb);
}


#define CTX 0x10000005
#define BIND 0xa7553952
static deviceHandle* dev; static HidControllerExtension* ext; static UsbTrb outTrb;
static BYTE *inBuf, *outBuf; static BYTE ver[2];
static volatile bool ligado, ocupado; static bool acessorio; static int passo;
static BYTE usuario; static DWORD ultimo, numero; static XINPUT_GAMEPAD pad;
static volatile DWORD visto; // VID:PID para o aviso de diagnostico
static const char* TXT[6]={"Ponte360","Controle360","Controle para 360","1.0","","1"};
static char strBuf[64];

static void SendInterruptRequest_();
static int recebeu(DWORD, int status){
    if(status || !ligado) return 0;
    BYTE x=0; for(int i=1;i<9;i++) x^=inBuf[i];
    if(inBuf[0]==0xA5 && x==inBuf[9]){
        static const WORD M[15]={0x1000,0x2000,0x4000,0x8000,0x100,0x200,0x20,0x10,0x40,0x80,0x400,1,2,4,8};
        WORD app=inBuf[1]|(inBuf[2]<<8), b=0;
        for(int i=0;i<15;i++) if(app&(1<<i)) b|=M[i];
        pad.wButtons=b; pad.bLeftTrigger=inBuf[3]; pad.bRightTrigger=inBuf[4];
        pad.sThumbLX=(signed char)inBuf[5]*258; pad.sThumbLY=(signed char)inBuf[6]*258;
        pad.sThumbRX=(signed char)inBuf[7]*258; pad.sThumbRY=(signed char)inBuf[8]*258;
        ultimo=GetTickCount(); numero++;
    }
    inBuf[0]=0;
    SendInterruptRequest_();
    return 0;
}
static void SendInterruptRequest_(){ SendInterruptRequest(dev,&ext->interruptTrb,inBuf,512,(DWORD)recebeu); }
static int enviou(DWORD,int){ ocupado=false; return 0; }

static int avancar(DWORD, int status);
static void controle(BYTE tipo,BYTE req,WORD idx,WORD len,void* d){
    SendControlRequest(dev,&ext->controlTrb,tipo,req,0,idx,len,d,(DWORD)avancar);
}
static bool abrir(int dir,UsbTrb* t){
    usb_endpoint_descriptor* e=UsbdGetEndpointDescriptor(dev,0,2 /*bulk*/,dir);
    return e && !NT_ERROR(UsbdOpenEndpoint(dev,2,e->bEndpointAddress,sw(e->wMaxPacketSize)&0x7FF,0,&t->endpoint));
}
static int avancar(DWORD, int status){
    if(status) return status;
    if(acessorio){ // depois de SET_CONFIGURATION
        if(!abrir(1,&ext->interruptTrb) || !abrir(0,&outTrb)) return 0;
        ligado=true; ocupado=false;
        XamUserBindDeviceCallback(BIND,CTX,0,false,&usuario);
        SendInterruptRequest_();
        return 0;
    }
    int p=passo++;
    if(p==0){ if(!ver[0]&&!ver[1]) return 0; }
    if(p<6){ strcpy(strBuf,TXT[p]); controle(0x40,52,(WORD)p,(WORD)(strlen(strBuf)+1),strBuf); }
    else if(p==6) controle(0x40,53,0,0,NULL); // o celular reconecta como 18D1:2D0x
    return 0;
}

static int AddHook(deviceHandle* h){
    usb_device_descriptor* d=UsbdGetDeviceDescriptor(h);
    usb_interface_descriptor* i=UsbdGetInterfaceDescriptor(h);
    WORD vid=sw(d->idVendor), pid=sw(d->idProduct);
    visto=((DWORD)vid<<16)|pid;
    bool acc = vid==0x18D1 && (pid==0x2D00||pid==0x2D01);
    bool celular = vid==0x2717 || vid==0x18D1; // Xiaomi ou Google
    if(dev || !(acc||celular) || i->bInterfaceNumber!=0)
        return DAdd.GetOriginal<decltype(&AddHook)>()(h);
    ext=new HidControllerExtension(); memset(ext,0,sizeof(*ext));
    dev=h; h->driver=ext; ext->deviceHandle=h; acessorio=acc; passo=0;
    UsbdAddDeviceComplete(h,0);
    NTSTATUS s=UsbdOpenDefaultEndpoint(h,(DWORD*)&ext->controlTrb);
    if(NT_ERROR(s)) return s;
    if(acc) SendControlRequest(h,&ext->controlTrb,0x00,9,1,0,0,NULL,(DWORD)avancar);
    else controle(0xC0,51,0,2,ver);
    return 0;
}
static int RemHook(deviceHandle* h){
    if(h!=dev) return DRem.GetOriginal<decltype(&RemHook)>()(h);
    bool estava=ligado; ligado=false; dev=NULL;
    h->driver->cleanupDone=1; delete h->driver; h->driver=NULL; ext=NULL;
    if(estava) XamUserBindDeviceCallback(BIND,CTX,0,true,0);
    return 0;
}

static bool meu(DWORD u){ if((u&0xFF)==0xFF) u=0; return ligado && u==usuario; }
static DWORD SetHook(DWORD u,DWORD f,XINPUT_VIBRATION* v,BYTE a,BYTE b,BYTE c){
    DWORD r=DSet.GetOriginal<decltype(&SetHook)>()(u,f,v,a,b,c);
    if(!meu(u)) return r;
    if(v && !ocupado){
        ocupado=true;
        outBuf[0]=0x5A; outBuf[1]=v->wLeftMotorSpeed>>8; outBuf[2]=v->wRightMotorSpeed>>8;
        SendInterruptRequest(dev,&outTrb,outBuf,3,(DWORD)enviou);
    }
    return ERROR_SUCCESS;
}
static DWORD CapsHook(DWORD x,DWORD u,DWORD f,XINPUT_CAPABILITIES_EX* c){
    DWORD r=DCaps.GetOriginal<decltype(&CapsHook)>()(x,u,f,c);
    if(!c || r!=ERROR_DEVICE_NOT_CONNECTED || !meu(u)) return r;
    memset(c,0,sizeof(*c));
    c->Type=XINPUT_DEVTYPE_GAMEPAD; c->SubType=XINPUT_DEVSUBTYPE_GAMEPAD;
    c->Vibration.wLeftMotorSpeed=c->Vibration.wRightMotorSpeed=0xFFFF;
    return ERROR_SUCCESS;
}
static NTSTATUS ReadHook(DWORD ctx,PDWORD n,PXINPUT_GAMEPAD g,PBOOL u){
    if(ctx!=CTX || !ligado) return DRead.GetOriginal<decltype(&ReadHook)>()(ctx,n,g,u);
    if(!g) return ERROR_INVALID_PARAMETER;
    if(GetTickCount()-ultimo>300){ memset(&pad,0,sizeof(pad)); numero++; }
    static DWORD guia;
    if((pad.wButtons&0x400) && GetTickCount()-guia>1000){ guia=GetTickCount(); XamInputSendXenonButtonPress(usuario); }
    *g=pad; if(n)*n=numero; if(u)*u=FALSE;
    return STATUS_SUCCESS;
}
// Mostra o VID:PID de tudo que chega ao gancho (diagnostico)
static DWORD WINAPI Avisos(LPVOID){
    static WCHAR msg[64]; DWORD antes=0;
    for(;;){
        Sleep(1000);
        if(visto!=antes){ antes=visto;
            swprintf_s(msg,L"Ponte360: USB %04X:%04X",antes>>16,antes&0xFFFF);
            XNotifyQueueUI(XNOTIFYUI_TYPE_GENERIC,XUSER_INDEX_ANY,XNOTIFYUI_PRIORITY_DEFAULT,msg,0);
        }
    }
}
BOOL APIENTRY DllMain(HANDLE, DWORD reason, PVOID){
    if(reason!=DLL_PROCESS_ATTACH) return TRUE;
    if(XboxKrnlVersion->Build!=17559) return FALSE;
    HANDLE k=GetModuleHandleA("xboxkrnl.exe"), x=GetModuleHandleA("xam.xex");
    void *set,*caps,*read;
    XexGetProcedureAddress(k,759,&UsbdGetDeviceDescriptor);
    XexGetProcedureAddress(k,744,&UsbdGetEndpointDescriptor);
    XexGetProcedureAddress(k,740,&UsbdAddDeviceComplete);
    XexGetProcedureAddress(k,746,&UsbdOpenDefaultEndpoint);
    XexGetProcedureAddress(k,747,&UsbdOpenEndpoint);
    XexGetProcedureAddress(k,748,&UsbdQueueAsyncTransfer);
    XexGetProcedureAddress(k,486,&read);
    XexGetProcedureAddress(x,685,&caps);
    XexGetProcedureAddress(x,402,&set);
    UsbdGetInterfaceDescriptor=(usb_interface_descriptor_func_t)0x800D8500;
    XamUserBindDeviceCallback=(xam_user_bind_device_callback_func_t)0x816D9060;
    inBuf=(BYTE*)calloc(1,512); outBuf=(BYTE*)calloc(1,512);
    DAdd=Detour((void*)0x800E4D68,(void*)AddHook); DAdd.Install();
    DRem=Detour((void*)0x800E4D28,(void*)RemHook); DRem.Install();
    DSet=Detour(set,(void*)SetHook); DSet.Install();
    DCaps=Detour(caps,(void*)CapsHook); DCaps.Install();
    DRead=Detour(read,(void*)ReadHook); DRead.Install();
    HANDLE t=0;
    ExCreateThread(&t,0,0,XapiThreadStartup,Avisos,NULL,(EX_CREATE_FLAG_SUSPENDED|EX_CREATE_FLAG_SYSTEM|0x18000424));
    XSetThreadProcessor(t,4); ResumeThread(t);
    return TRUE;
}
