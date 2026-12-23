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
    web.loadUrl("file:///android_asset/index.html");
  }
  @JavascriptInterface public synchronized String send(String csv){
    try{
      if(out==null){
        UsbManager m=(UsbManager)getSystemService(USB_SERVICE);
        UsbAccessory[] l=m.getAccessoryList();
        if(l==null) return "Aguardando Xbox";
        if(!m.hasPermission(l[0])){
          if(!pediu){pediu=true;m.requestPermission(l[0],PendingIntent.getBroadcast(this,0,
            new Intent("br.ponte360.USB").setPackage(getPackageName()),PendingIntent.FLAG_IMMUTABLE));}
          return "Autorize o USB";
        }
        fd=m.openAccessory(l[0]);
        out=new FileOutputStream(fd.getFileDescriptor());
        final FileInputStream in=new FileInputStream(fd.getFileDescriptor());
        new Thread(()->{byte[] r=new byte[16384];
          try{int n;while((n=in.read(r))>=0)if(n>=3&&r[0]==0x5A)vibrar(Math.max(r[1]&255,r[2]&255));}catch(IOException e){}
          vibrar(0);}).start();
      }
      String[] s=csv.split(",");byte[] p=new byte[s.length];
      for(int i=0;i<s.length;i++)p[i]=(byte)Integer.parseInt(s[i]);
      out.write(p);
      return "Conectado";
    }catch(Exception e){
      try{fd.close();}catch(Exception x){}
      out=null;pediu=false;return "Desconectado";
    }
  }
  void vibrar(int forca){
    Vibrator v=(Vibrator)getSystemService(VIBRATOR_SERVICE);
    InputDevice d=controleFisico;
    if(d!=null&&d.getVibrator().hasVibrator())v=d.getVibrator();
    if(forca==0)v.cancel();
    else v.vibrate(VibrationEffect.createOneShot(2000,forca));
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
    for(int a:EIXOS){float v=e.getAxisValue(a);
      js("tecla('a"+a+"+',"+Math.max(0,v)+");tecla('a"+a+"-',"+Math.max(0,-v)+")");}
    return true;
  }
}
