package br.ponte360;
import android.app.*;import android.content.*;import android.hardware.usb.*;import android.os.*;import android.view.*;import android.webkit.*;
import java.io.*;

public class MainActivity extends Activity {
  WebView web; FileOutputStream out; ParcelFileDescriptor fd; boolean pediu; InputDevice controleFisico;
  final int[] EIXOS={0,1,11,14,15,16,17,18,22,23}; // X,Y,Z,RZ,HAT,gatilhos,gas,freio
  protected void onCreate(Bundle b){
    super.onCreate(b);
    getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
    web=new WebView(this);
    web.getSettings().setJavaScriptEnabled(true);
    web.getSettings().setDomStorageEnabled(true);
    web.setWebChromeClient(new WebChromeClient());
    web.addJavascriptInterface(this,"Android");
    setContentView(web);
    registerReceiver(saiu,new IntentFilter(UsbManager.ACTION_USB_ACCESSORY_DETACHED));
    web.loadUrl("file:///android_asset/index.html");
  }
  // A tela so deixa o ultimo pacote; outra thread escreve no USB
  final java.util.concurrent.atomic.AtomicReference<byte[]> pendente=new java.util.concurrent.atomic.AtomicReference<>();
  volatile long escrevendo=0;
  String anterior; long enviado; // so envia quando algo muda
  @JavascriptInterface public synchronized String send(String csv){
    try{
      if(out==null){
        UsbManager m=(UsbManager)getSystemService(USB_SERVICE);
        UsbAccessory[] l=m.getAccessoryList();
        if(l==null){pediu=false;return "Aguardando Xbox";}
        if(!m.hasPermission(l[0])){
          if(!pediu){pediu=true;m.requestPermission(l[0],PendingIntent.getBroadcast(this,0,
            new Intent("br.ponte360.USB").setPackage(getPackageName()),PendingIntent.FLAG_IMMUTABLE));}
          return "Autorize o USB";
        }
        fd=m.openAccessory(l[0]);
        if(fd==null)return "Falha ao abrir";
        final FileOutputStream o=new FileOutputStream(fd.getFileDescriptor());
        final FileInputStream in=new FileInputStream(fd.getFileDescriptor());
        out=o;escrevendo=0;anterior=null;
        new Thread(()->{byte[] r=new byte[16384];
          try{int n;while((n=in.read(r))>=0)if(n>=3&&r[0]==0x5A)vibrar(Math.max(r[1]&255,r[2]&255));}catch(IOException e){}
          vibrar(0);}).start();
        new Thread(()->{
          try{while(out==o){
            byte[] p=pendente.getAndSet(null);
            if(p==null){Thread.sleep(4);continue;}
            escrevendo=SystemClock.uptimeMillis();o.write(p);escrevendo=0;
          }}catch(Exception e){fechar(o);}
        }).start();
      }
      String[] s=csv.split(",");byte[] p=new byte[s.length];
      for(int i=0;i<s.length;i++)p[i]=(byte)Integer.parseInt(s[i]);
      // parado: nada vai pelo cabo. Segurando um botao: repete a cada 100 ms
      boolean neutro=csv.equals("165,0,0,0,0,0,0,0,0,0");
      long agora=SystemClock.uptimeMillis();
      if(!csv.equals(anterior)||(!neutro&&agora-enviado>100)){pendente.set(p);anterior=csv;enviado=agora;}
      long t=escrevendo;
      return t!=0&&SystemClock.uptimeMillis()-t>1000?"Xbox nao esta lendo":"Conectado";
    }catch(Exception e){fechar(out);return "Desconectado";}
  }
  synchronized void fechar(FileOutputStream qual){
    if(qual!=out)return;
    out=null;pediu=false;escrevendo=0;
    try{fd.close();}catch(Exception e){}
  }
  final BroadcastReceiver saiu=new BroadcastReceiver(){
    public void onReceive(Context c,Intent i){fechar(out);}
  };
  void vibrar(int forca){
    Vibrator v=(Vibrator)getSystemService(VIBRATOR_SERVICE);
    InputDevice d=controleFisico;
    if(d!=null&&d.getVibrator().hasVibrator())v=d.getVibrator();
    if(forca==0)v.cancel();
    else v.vibrate(VibrationEffect.createOneShot(2000,forca));
  }
  public void onWindowFocusChanged(boolean f){
    super.onWindowFocusChanged(f);
    if(f)getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY|View.SYSTEM_UI_FLAG_HIDE_NAVIGATION|View.SYSTEM_UI_FLAG_FULLSCREEN);
  }
  InputDevice fisico(){
    for(int id:InputDevice.getDeviceIds()){InputDevice d=InputDevice.getDevice(id);
      // controle de verdade tem analógico; o sensor de digital não tem
      if(d!=null&&!d.isVirtual()&&(d.getSources()&InputDevice.SOURCE_JOYSTICK)==InputDevice.SOURCE_JOYSTICK
         &&d.getMotionRange(MotionEvent.AXIS_X)!=null&&!d.getName().startsWith("uinput"))return d;}
    return null;
  }
  @JavascriptInterface public String controles(){InputDevice d=fisico();return d==null?"nenhum":d.getName();}
  @JavascriptInterface public String testarVibracao(boolean noControle,int forca){
    Vibrator v;
    if(noControle){InputDevice d=fisico();if(d==null)return "Nenhum controle conectado";v=d.getVibrator();}
    else v=(Vibrator)getSystemService(VIBRATOR_SERVICE);
    if(!v.hasVibrator())return "O Android não tem acesso à vibração deste aparelho";
    v.vibrate(VibrationEffect.createOneShot(600,forca));
    return "Vibrando…";
  }
  void js(String s){web.evaluateJavascript(s,null);}
  static boolean controle(int s){
    return (s&InputDevice.SOURCE_GAMEPAD)==InputDevice.SOURCE_GAMEPAD||(s&InputDevice.SOURCE_JOYSTICK)==InputDevice.SOURCE_JOYSTICK;
  }
  public boolean dispatchKeyEvent(KeyEvent e){
    if(!controle(e.getSource()))return super.dispatchKeyEvent(e);
    controleFisico=e.getDevice();
    js("tecla('k"+e.getKeyCode()+"',"+(e.getAction()==KeyEvent.ACTION_DOWN?1:0)+")");
    return true;
  }
  public boolean dispatchGenericMotionEvent(MotionEvent e){
    if(!controle(e.getSource()))return super.dispatchGenericMotionEvent(e);
    InputDevice d=e.getDevice();
    boolean temZ=d.getMotionRange(MotionEvent.AXIS_Z)!=null;
    for(InputDevice.MotionRange r:d.getMotionRanges()){
      int a=r.getAxis();float v=e.getAxisValue(a);
      // em alguns controles o L2/R2 vem em RX/RY, indo de -1 a 1
      if(temZ&&(a==MotionEvent.AXIS_RX||a==MotionEvent.AXIS_RY))v=(v-r.getMin())/r.getRange();
      js("tecla('a"+a+"+',"+Math.max(0,v)+");tecla('a"+a+"-',"+Math.max(0,-v)+")");
    }
    return true;
  }
}
