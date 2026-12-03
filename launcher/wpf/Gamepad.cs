using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

// [v0.4.0, 2026-11-24] Controllers for the launcher (the Fatal Frame II launcher's controller navigation, the Ultraman
// launcher's SDL detection): the game's own SDL2.dll next to the launcher, loaded on first use. A missing or old DLL only
// turns this off. The launcher reads controllers only while its window is in front, and releases SDL before the game
// starts (some controllers allow one HID reader) and opens it again when the game has exited.
internal sealed class LauncherPads {
 const uint InitGameController=0x00002000u;
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern int SDL_Init(uint flags);
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern int SDL_InitSubSystem(uint flags);
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern void SDL_QuitSubSystem(uint flags);
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern int SDL_SetHint([MarshalAs(UnmanagedType.LPStr)]string name,[MarshalAs(UnmanagedType.LPStr)]string value);
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern void SDL_PumpEvents();
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern int SDL_NumJoysticks();
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern int SDL_IsGameController(int index);
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern IntPtr SDL_GameControllerOpen(int index);
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern void SDL_GameControllerClose(IntPtr pad);
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern void SDL_GameControllerUpdate();
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern int SDL_GameControllerGetAttached(IntPtr pad);
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern byte SDL_GameControllerGetButton(IntPtr pad,int button);
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern short SDL_GameControllerGetAxis(IntPtr pad,int axis);
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern IntPtr SDL_GameControllerNameForIndex(int index);
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern int SDL_GameControllerTypeForIndex(int index);
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern int SDL_JoystickGetDeviceInstanceID(int index);
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern IntPtr SDL_GameControllerGetJoystick(IntPtr pad);
 [DllImport("SDL2.dll",CallingConvention=CallingConvention.Cdecl)]static extern int SDL_JoystickInstanceID(IntPtr joystick);

 // Buttons as bits (A B X Y Back Start, the shoulders, the D-pad; the left stick folds into the D-pad).
 internal const int A=1,B=2,X=4,Y=8,Back=16,Start=32,LB=64,RB=128,Up=256,Down=512,Left=1024,Right=2048;
 internal sealed class Info { internal string Name; internal int Family; } // 1 PlayStation, 2 Xbox layout, 3 Nintendo
 readonly List<KeyValuePair<int,IntPtr>> open=new List<KeyValuePair<int,IntPtr>>(); // instance id, handle
 bool ready,failed;
 internal bool Available{get{return ready;}}

 internal bool Open(){if(ready)return true;if(failed)return false;
  try{SDL_SetHint("SDL_JOYSTICK_ALLOW_BACKGROUND_EVENTS","1");SDL_SetHint("SDL_JOYSTICK_HIDAPI","1");
   ready=SDL_Init(0)==0&&SDL_InitSubSystem(InitGameController)==0;}
  catch(DllNotFoundException){failed=true;ready=false;}catch(EntryPointNotFoundException){failed=true;ready=false;}catch(BadImageFormatException){failed=true;ready=false;}
  return ready;}
 internal void Release(){if(!ready)return;try{foreach(var p in open)SDL_GameControllerClose(p.Value);open.Clear();SDL_QuitSubSystem(InitGameController);}catch(Exception){}ready=false;}

 void Scan(){
  for(int i=open.Count-1;i>=0;i--)if(SDL_GameControllerGetAttached(open[i].Value)==0){SDL_GameControllerClose(open[i].Value);open.RemoveAt(i);}
  int count=SDL_NumJoysticks();
  for(int i=0;i<count;i++){if(SDL_IsGameController(i)==0)continue;int id=SDL_JoystickGetDeviceInstanceID(i);if(id<0||open.Exists(p=>p.Key==id))continue;IntPtr pad=SDL_GameControllerOpen(i);if(pad!=IntPtr.Zero)open.Add(new KeyValuePair<int,IntPtr>(SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad)),pad));}
 }

 // Buttons held on any controller now (0 when SDL is off).
 internal int Poll(){if(!ready)return 0;int bits=0;
  try{SDL_PumpEvents();SDL_GameControllerUpdate();Scan();
   foreach(var p in open){IntPtr pad=p.Value;
    int[] map={0,A, 1,B, 2,X, 3,Y, 4,Back, 6,Start, 9,LB, 10,RB, 11,Up, 12,Down, 13,Left, 14,Right};
    for(int i=0;i<map.Length;i+=2)if(SDL_GameControllerGetButton(pad,map[i])!=0)bits|=map[i+1];
    short x=SDL_GameControllerGetAxis(pad,0),y=SDL_GameControllerGetAxis(pad,1);
    if(x<-20000)bits|=Left;else if(x>20000)bits|=Right;if(y<-20000)bits|=Up;else if(y>20000)bits|=Down;}
  }catch(Exception){Release();failed=true;}
  return bits;}

 // The attached controllers in SDL order (the game gives 1P the first and 2P the second).
 internal List<Info> Describe(){var list=new List<Info>();if(!ready)return list;
  try{SDL_PumpEvents();for(int i=0,n=SDL_NumJoysticks();i<n;i++){if(SDL_IsGameController(i)==0)continue;IntPtr name=SDL_GameControllerNameForIndex(i);int type=SDL_GameControllerTypeForIndex(i);
   list.Add(new Info{Name=name==IntPtr.Zero?"手柄":Utf8(name),Family=type==3||type==4||type==7?1:type==5||(type>=11&&type<=13)?3:2});}}
  catch(Exception){}
  return list;}
 static string Utf8(IntPtr p){int n=0;while(Marshal.ReadByte(p,n)!=0)n++;var b=new byte[n];Marshal.Copy(p,b,0,n);return System.Text.Encoding.UTF8.GetString(b);}
}
