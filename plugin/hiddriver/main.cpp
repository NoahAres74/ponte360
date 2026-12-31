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
static Detour DAdd, DRem, DSet, DCaps, DRead, DLook;
// Eventos para o ponte360.log (o USB nao pode gravar arquivo direto)
static volatile LONG nEv=0; static DWORD evT[64],evA[64],evB[64];
static void Anotar(DWORD t,DWORD a,DWORD b){
    LONG i=InterlockedIncrement(&nEv)-1; i&=63; evA[i]=a; evB[i]=b; evT[i]=t;
}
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
#define MAXC 2
struct Celular {
    deviceHandle* volatile dev; HidControllerExtension* ext; UsbTrb outTrb;
    BYTE *inBuf, *outBuf; BYTE ver[2]; char strBuf[64];
    volatile bool ligado, ocupado, temVib; volatile DWORD vib; bool acessorio; int passo, erros;
    BYTE usuario; DWORD ultimo, numero, guia; XINPUT_GAMEPAD pad;
};
static Celular C[MAXC];
// Memoria do USB dentro do plugin: nada alocado na hora, nada some ao trocar de programa
static HidControllerExtension EXT[MAXC][4]; static int vezEXT[MAXC];
__declspec(align(16)) static BYTE IN_[MAXC][512];
__declspec(align(16)) static BYTE OUT_[MAXC][512];
static volatile LONG avisar=-1;
static const char* TXT[6]={"Ponte360","Controle360","Controle para 360","1.0","","1"};

// Um retorno de chamada por celular, para saber de quem veio
static void recebeu_(int n,int status);
static void avancar_(int n,int status);
template<int N> static int RX(DWORD,int s){ recebeu_(N,s); return 0; }
template<int N> static int AV(DWORD,int s){ avancar_(N,s); return s; }
template<int N> static int TX(DWORD,int){ C[N].ocupado=false; return 0; }
typedef int(*CB)(DWORD,int);
static const CB rx[MAXC]={RX<0>,RX<1>};
static const CB av[MAXC]={AV<0>,AV<1>};
static const CB tx[MAXC]={TX<0>,TX<1>};

static void ler(int n){ SendInterruptRequest(C[n].dev,&C[n].ext->interruptTrb,C[n].inBuf,512,(DWORD)rx[n]); }

static void recebeu_(int n,int status){
    Celular& c=C[n];
    if(!c.ligado) return;
    if(status){ Anotar(5,n+1,status); return; } // erro ou cabo retirado: nao pede de novo
    BYTE* p=c.inBuf;
    BYTE x=0; for(int i=1;i<9;i++) x^=p[i];
    if(p[0]==0xA5 && x==p[9]){
        static const WORD M[15]={0x1000,0x2000,0x4000,0x8000,0x100,0x200,0x20,0x10,0x40,0x80,0x400,1,2,4,8};
        WORD app=p[1]|(p[2]<<8), b=0;
        for(int i=0;i<15;i++) if(app&(1<<i)) b|=M[i];
        c.pad.wButtons=b; c.pad.bLeftTrigger=p[3]; c.pad.bRightTrigger=p[4];
        c.pad.sThumbLX=(signed char)p[5]*258; c.pad.sThumbLY=(signed char)p[6]*258;
        c.pad.sThumbRX=(signed char)p[7]*258; c.pad.sThumbRY=(signed char)p[8]*258;
        c.ultimo=GetTickCount(); c.numero++;
    }
    p[0]=0;
    ler(n);
}
static void controle(int n,BYTE tipo,BYTE req,WORD idx,WORD len,void* d){
    SendControlRequest(C[n].dev,&C[n].ext->controlTrb,tipo,req,0,idx,len,d,(DWORD)av[n]);
}
static bool abrir(int n,int dir,UsbTrb* t){
    usb_endpoint_descriptor* e=UsbdGetEndpointDescriptor(C[n].dev,0,2 /*bulk*/,dir);
    if(e) Anotar(6,e->bEndpointAddress,sw(e->wMaxPacketSize));
    return e && !NT_ERROR(UsbdOpenEndpoint(C[n].dev,2,e->bEndpointAddress,sw(e->wMaxPacketSize)&0x7FF,0,&t->endpoint));
}
static void avancar_(int n,int status){
    Celular& c=C[n];
    Anotar(2,n+1,status);
    if(status || !c.dev) return;
    if(c.acessorio){ // depois de SET_CONFIGURATION
        if(!abrir(n,1,&c.ext->interruptTrb) || !abrir(n,0,&c.outTrb)){ Anotar(3,0,0); return; }
        Anotar(3,1,0);
        c.ligado=true;
        XamUserBindDeviceCallback(BIND+n,CTX+n,0,false,&c.usuario);
        ler(n);
        avisar=n;
        return;
    }
    int p=c.passo++;
    if(p==0 && !c.ver[0] && !c.ver[1]) return;
    if(p<6){ strcpy(c.strBuf,TXT[p]); controle(n,0x40,52,(WORD)p,(WORD)(strlen(c.strBuf)+1),c.strBuf); }
    else if(p==6) controle(n,0x40,53,0,0,NULL);
}

// So aparelho com cara de celular: pendrive, teclado e controle ficam de fora
static bool ehCelular(WORD vid,WORD pid,BYTE classe){
    if(vid==0x18D1 && (pid==0x2D00||pid==0x2D01)) return true;
    if(classe!=0x06 && classe!=0xFF) return false;
    static const WORD V[]={
        0x22D9, // Oppo, Realme
        0x2717, // Xiaomi, Redmi, Poco
        0x0E8D, // MediaTek
        0x05C6, // Qualcomm (Snapdragon)
        0x18D1, // Google
        0x2A70, // OnePlus
        0x2D95, // Vivo
        0x04E8, // Samsung
        0x22B8, // Motorola
        0x12D1, // Huawei, Honor
        0x0FCE, // Sony
        0x1004, // LG
        0x0B05, // Asus
        0x17EF, // Lenovo
        0x19D2, // ZTE
        0x1BBB, // TCL, Alcatel
        0x2E04  // Nokia
    };
    for(int i=0;i<sizeof(V)/sizeof(V[0]);i++) if(V[i]==vid) return true;
    return false;
}
static int livre(){ for(int i=0;i<MAXC;i++) if(!C[i].dev) return i; return -1; }

static int AddHook(deviceHandle* h){
    usb_device_descriptor* d=UsbdGetDeviceDescriptor(h);
    BYTE* i=(BYTE*)UsbdGetInterfaceDescriptor(h);
    WORD vid=sw(d->idVendor), pid=sw(d->idProduct);
    int n=livre();
    if(n<0 || i[2]!=0 || !ehCelular(vid,pid,i[5]))
        return DAdd.GetOriginal<decltype(&AddHook)>()(h);
    Celular& c=C[n];
    c.ext=&EXT[n][vezEXT[n]++&3]; memset(c.ext,0,sizeof(*c.ext));
    c.ligado=false; c.ocupado=false; c.temVib=false; c.passo=0; c.erros=0; c.ver[0]=c.ver[1]=0;
    memset(&c.pad,0,sizeof(c.pad));
    c.acessorio = vid==0x18D1 && (pid==0x2D00||pid==0x2D01);
    c.dev=h; h->driver=c.ext; c.ext->deviceHandle=h;
    UsbdAddDeviceComplete(h,0);
    NTSTATUS s=UsbdOpenDefaultEndpoint(h,(DWORD*)&c.ext->controlTrb);
    if(NT_ERROR(s)) return s;
    if(c.acessorio) SendControlRequest(h,&c.ext->controlTrb,0x00,9,1,0,0,NULL,(DWORD)av[n]);
    else controle(n,0xC0,51,0,2,c.ver);
    return 0;
}
static int RemHook(deviceHandle* h){
    for(int n=0;n<MAXC;n++){
        Celular& c=C[n];
        if(c.dev!=h) continue;
        Anotar(4,n+1,0);
        bool estava=c.ligado; c.ligado=false; c.dev=NULL;
        h->driver->cleanupDone=1; h->driver=NULL; c.ext=NULL; // sem delete: o kernel ainda pode usar
        if(estava) XamUserBindDeviceCallback(BIND+n,CTX+n,0,true,0);
        return 0;
    }
    return DRem.GetOriginal<decltype(&RemHook)>()(h);
}
static void* LookHook(BYTE* ctx, BYTE* iface){
    WORD vid=sw(*(WORD*)(ctx+84)), pid=sw(*(WORD*)(ctx+86));
    void* r=DLook.GetOriginal<decltype(&LookHook)>()(ctx,iface);
    Anotar(1,((DWORD)vid<<16)|pid,((DWORD)iface[2]<<24)|((DWORD)iface[5]<<16)|((DWORD)iface[6]<<8)|iface[7]);
    if(livre()>=0 && iface[2]==0 && ehCelular(vid,pid,iface[5]))
        return (void*)0x80172274; // driver HID do kernel -> AddHook
    return r;
}

static int dono(DWORD u){
    if((u&0xFF)==0xFF) u=0;
    for(int n=0;n<MAXC;n++) if(C[n].ligado && C[n].usuario==u) return n;
    return -1;
}
static DWORD SetHook(DWORD u,DWORD f,XINPUT_VIBRATION* v,BYTE a,BYTE b,BYTE e){
    DWORD r=DSet.GetOriginal<decltype(&SetHook)>()(u,f,v,a,b,e);
    int n=dono(u);
    if(n<0) return r;
    if(v){ C[n].vib=(v->wLeftMotorSpeed&0xFF00)|(v->wRightMotorSpeed>>8); if(!C[n].temVib){ C[n].temVib=true; Anotar(7,n+1,C[n].vib); } } // so registra
    return ERROR_SUCCESS;
}
static DWORD CapsHook(DWORD x,DWORD u,DWORD f,XINPUT_CAPABILITIES_EX* p){
    DWORD r=DCaps.GetOriginal<decltype(&CapsHook)>()(x,u,f,p);
    if(!p || r!=ERROR_DEVICE_NOT_CONNECTED || dono(u)<0) return r;
    memset(p,0,sizeof(*p));
    p->Type=XINPUT_DEVTYPE_GAMEPAD; p->SubType=XINPUT_DEVSUBTYPE_GAMEPAD;
    p->Vibration.wLeftMotorSpeed=p->Vibration.wRightMotorSpeed=0xFFFF;
    return ERROR_SUCCESS;
}
static NTSTATUS ReadHook(DWORD ctx,PDWORD num,PXINPUT_GAMEPAD g,PBOOL u){
    DWORD n=ctx-CTX;
    if(n>=MAXC || !C[n].ligado) return DRead.GetOriginal<decltype(&ReadHook)>()(ctx,num,g,u);
    if(!g) return ERROR_INVALID_PARAMETER;
    Celular& c=C[n];
    if(GetTickCount()-c.ultimo>300){ memset(&c.pad,0,sizeof(c.pad)); c.numero++; }
    if((c.pad.wButtons&0x400) && GetTickCount()-c.guia>1000){ c.guia=GetTickCount(); XamInputSendXenonButtonPress(c.usuario); }
    *g=c.pad; if(num)*num=c.numero; if(u)*u=FALSE;
    return STATUS_SUCCESS;
}
static void Registrar(const char* texto){
    HANDLE f=CreateFileA("P360:\\ponte360.log",GENERIC_WRITE,FILE_SHARE_READ,NULL,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,NULL);
    if(f==INVALID_HANDLE_VALUE) return;
    DWORD n; SetFilePointer(f,0,NULL,FILE_END);
    WriteFile(f,texto,(DWORD)strlen(texto),&n,NULL);
    CloseHandle(f);
}
static DWORD WINAPI Avisos(LPVOID){
    static WCHAR msg[64]; LONG lidos=0;
    Sleep(20000);
    STRING nome, alvo;
    RtlInitAnsiString(&nome,"\\System??\\P360:");
    RtlInitAnsiString(&alvo,"\\Device\\Harddisk0\\Partition1");
    ObCreateSymbolicLink(&nome,&alvo);
    DeleteFileA("P360:\\ponte360_anterior.log"); // guarda o log de antes de um travamento
    MoveFileA("P360:\\ponte360.log","P360:\\ponte360_anterior.log");
    Registrar("carregado\r\n");
    for(;;){
        Sleep(1000);
        while(lidos<nEv){
            int i=lidos++&63; char l[80];
            if(evT[i]==1) sprintf_s(l,"aparelho %04X:%04X interface %u classe %02X/%02X/%02X\r\n",evA[i]>>16,evA[i]&0xFFFF,evB[i]>>24,(evB[i]>>16)&255,(evB[i]>>8)&255,evB[i]&255);
            else if(evT[i]==2) sprintf_s(l,"celular %u aoa status %08X\r\n",evA[i],evB[i]);
            else if(evT[i]==3) sprintf_s(l,"endpoints %s\r\n",evA[i]?"ok":"falharam");
            else if(evT[i]==6) sprintf_s(l,"endpoint %02X tamanho %u\r\n",evA[i],evB[i]);
            else if(evT[i]==5) sprintf_s(l,"celular %u leitura parou %08X\r\n",evA[i],evB[i]);
            else if(evT[i]==7) sprintf_s(l,"celular %u vibracao pedida %04X (envio desligado)\r\n",evA[i],evB[i]);
            else sprintf_s(l,"celular %u removido\r\n",evA[i]);
            Registrar(l);
        }
        LONG a=InterlockedExchange(&avisar,-1);
        if(a>=0){
            swprintf_s(msg,L"Ponte360: celular %d conectado (jogador %d)",a+1,C[a].usuario+1);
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
    for(int n=0;n<MAXC;n++){ C[n].inBuf=IN_[n]; C[n].outBuf=OUT_[n]; }
    DLook=Detour((void*)0x800D6278,(void*)LookHook); DLook.Install();
    DAdd=Detour((void*)0x800E4D68,(void*)AddHook); DAdd.Install();
    DRem=Detour((void*)0x800E4D28,(void*)RemHook); DRem.Install();
    DSet=Detour(set,(void*)SetHook); DSet.Install();
    DCaps=Detour(caps,(void*)CapsHook); DCaps.Install();
    DRead=Detour(read,(void*)ReadHook); DRead.Install();
    // Permite notificacoes sem o JRPC2 (do hiddriver360, creditos a crow)
    BYTE* aviso=NULL; XexGetProcedureAddress(x,1183,&aviso);
    if(aviso && *(WORD*)(aviso+48)==0x409A) *(WORD*)(aviso+48)=0x4800;
    HANDLE t=0;
    ExCreateThread(&t,0,0,XapiThreadStartup,Avisos,NULL,(EX_CREATE_FLAG_SUSPENDED|EX_CREATE_FLAG_SYSTEM|0x18000424));
    XSetThreadProcessor(t,4); ResumeThread(t);
    return TRUE;
}
