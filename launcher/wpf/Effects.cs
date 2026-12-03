using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Media.Effects;
using System.Windows.Threading;

// v0.4.0 (2026-11-24) "indigo cloth and blade light": the launcher's one bold element. Indigo (the cover's blue, Soki the
// Blue Demon) graded like dyed cloth, and a single sword's light cutting from lower left to upper right behind the game
// case, with a glint running along it now and then. On the settings pages the blade is dimmed and pushed to the edge.
// One bounded scene clock; no audio, worker process, video or network dependency.
internal sealed class BladeBackdrop:FrameworkElement {
 readonly bool contrast,home;
 internal double Time; internal int Intensity=2;
 readonly Brush cloth,haze,mote;
 internal BladeBackdrop(bool hc,bool homePage){contrast=hc;home=homePage;IsHitTestVisible=false;
  var g=new LinearGradientBrush(Color.FromRgb(0x16,0x25,0x3F),Color.FromRgb(0x0A,0x12,0x22),90);g.Freeze();cloth=g;
  var r=new RadialGradientBrush(Color.FromArgb(home?(byte)120:(byte)60,0x2A,0x4A,0x84),Color.FromArgb(0,0x2A,0x4A,0x84));r.Freeze();haze=r;
  mote=RefinedWindow.Brush("#B8E4FF");
 }
 static Pen Stroke(Point a,Point b,Color c,double alpha,double width){
  // Fades in from the lower end and out at the upper end, as light along a blade.
  var brush=new LinearGradientBrush{MappingMode=BrushMappingMode.Absolute,StartPoint=a,EndPoint=b};
  brush.GradientStops.Add(new GradientStop(Color.FromArgb(0,c.R,c.G,c.B),0));
  brush.GradientStops.Add(new GradientStop(Color.FromArgb((byte)(255*alpha),c.R,c.G,c.B),.38));
  brush.GradientStops.Add(new GradientStop(Color.FromArgb((byte)(255*alpha*.85),c.R,c.G,c.B),.78));
  brush.GradientStops.Add(new GradientStop(Color.FromArgb(0,c.R,c.G,c.B),1));
  brush.Freeze();var pen=new Pen(brush,width){StartLineCap=PenLineCap.Round,EndLineCap=PenLineCap.Round};pen.Freeze();return pen;}
 protected override void OnRender(DrawingContext c){double w=ActualWidth,h=ActualHeight;if(w<1||h<1)return;
  if(contrast){c.DrawRectangle(SystemColors.WindowBrush,null,new Rect(0,0,w,h));return;}
  c.DrawRectangle(cloth,null,new Rect(0,0,w,h));
  double cx=home?w*.74:w*.9;c.DrawEllipse(haze,null,new Point(cx,h*.5),w*.42,h*.62);
  var a=home?new Point(w*.40,h*1.02):new Point(w*.70,h*1.02);var b=home?new Point(w*1.02,h*.06):new Point(w*1.04,h*.30);
  double dim=home?1:.45;var onibi=Color.FromRgb(0x8A,0xD2,0xFF);var steel=Color.FromRgb(0xEA,0xF6,0xFF);
  c.DrawLine(Stroke(a,b,onibi,.05*dim,70),a,b);c.DrawLine(Stroke(a,b,onibi,.10*dim,28),a,b);c.DrawLine(Stroke(a,b,onibi,.24*dim,9),a,b);c.DrawLine(Stroke(a,b,steel,.85*dim,1.6),a,b);
  if(Intensity>0){
   // The glint: every 7 s a short bright run travels up the blade (the cycle's last 2.4 s are quiet).
   double phase=(Time%7.0)/4.6;
   if(phase<1){double s=.12+phase*.8,half=.05;var p0=new Point(a.X+(b.X-a.X)*(s-half),a.Y+(b.Y-a.Y)*(s-half));var p1=new Point(a.X+(b.X-a.X)*(s+half),a.Y+(b.Y-a.Y)*(s+half));
    c.DrawLine(Stroke(p0,p1,steel,.9*dim,3.2),p0,p1);c.DrawLine(Stroke(p0,p1,onibi,.35*dim,16),p0,p1);}
   // A few embers drifting up near the blade (fewer with the soft motion level).
   int count=Intensity==2?9:4;for(int i=0;i<count;i++){double u=(i*.61803398875)%1,rise=(Time*.018*(1+i%3)+i*.137)%1;
    var at=new Point(a.X+(b.X-a.X)*u+Math.Sin(Time*.3+i)*14,a.Y+(b.Y-a.Y)*u-rise*h*.22);
    c.PushOpacity((1-rise)*(.18+.2*(i%2))*dim);c.DrawEllipse(mote,null,at,i%3==0?1.6:1,i%3==0?1.6:1);c.Pop();}}
 }
}

internal sealed partial class RefinedWindow {
 internal int MotionLevel=2;internal BladeBackdrop Backdrop;internal FrameworkElement CoverView;
 internal bool TimerRunning{get{return clock!=null&&clock.IsEnabled;}}
 internal long Ticks; internal double SceneTime;
 internal bool EffectiveMotion{get{return Motion&&MotionLevel>0&&!Contrast&&!Model.Busy&&SystemParameters.ClientAreaAnimation;}}
 DispatcherTimer clock;readonly Stopwatch elapsed=new Stopwatch();double last;
 TranslateTransform coverTranslate;RotateTransform coverRotate;SkewTransform coverSkew;
 DropShadowEffect launchGlow;double targetX,targetY,currentX,currentY; bool motionClosed;
 readonly List<Button> hoverButtons=new List<Button>();
 internal void SetupMotion(){if(clock!=null)return;clock=new DispatcherTimer(DispatcherPriority.Background);clock.Tick+=Tick;elapsed.Start();last=0;StateChanged+=MotionStateChanged;IsVisibleChanged+=MotionVisibleChanged;Activated+=MotionStateChanged;Deactivated+=MotionStateChanged;ConfigureMotion();}
 void MotionVisibleChanged(object sender,DependencyPropertyChangedEventArgs e){ConfigureMotion();}
 void MotionStateChanged(object sender,EventArgs e){ConfigureMotion();}
 internal void ConfigureMotion(){if(clock==null||motionClosed)return;
  clock.Stop();bool run=EffectiveMotion&&IsVisible&&WindowState!=WindowState.Minimized;
  if(run){clock.Interval=TimeSpan.FromMilliseconds(IsActive?(MotionLevel==2?33:50):166);last=elapsed.Elapsed.TotalSeconds;clock.Start();}
  else{ResetMotion();}
  if(Backdrop!=null){Backdrop.Intensity=MotionLevel;Backdrop.InvalidateVisual();}
 }
 void ResetMotion(){targetX=targetY=currentX=currentY=0;if(coverTranslate!=null){coverTranslate.X=coverTranslate.Y=0;coverRotate.Angle=0;coverSkew.AngleX=coverSkew.AngleY=0;}if(launchGlow!=null)launchGlow.Opacity=0;
  foreach(var b in hoverButtons){b.BeginAnimation(UIElement.OpacityProperty,null);b.RenderTransform.BeginAnimation(TranslateTransform.XProperty,null);}hoverButtons.RemoveAll(b=>!b.IsLoaded);
  if(ContentSurface!=null){ContentSurface.BeginAnimation(UIElement.OpacityProperty,null);var tr=ContentSurface.RenderTransform as TranslateTransform;if(tr!=null){tr.BeginAnimation(TranslateTransform.YProperty,null);tr.Y=0;}}
 }
 void Tick(object sender,EventArgs e){double now=elapsed.Elapsed.TotalSeconds;SceneTime+=Math.Min(.25,now-last);last=now;Ticks++;SetSceneTime(SceneTime);}
 internal void SetSceneTime(double t){SceneTime=t;if(Backdrop!=null){Backdrop.Time=t;Backdrop.InvalidateVisual();}double force=MotionLevel==2?1:.45;
  currentX+=(targetX-currentX)*.14;currentY+=(targetY-currentY)*.14;
  if(CoverView!=null&&coverTranslate!=null){coverTranslate.Y=Math.Sin(t*.85)*6*force+currentY*2;coverTranslate.X=Math.Sin(t*.4)*2*force+currentX*3;coverRotate.Angle=Math.Sin(t*.48)*.55*force+currentX*.7;coverSkew.AngleY=-currentX*1.5;coverSkew.AngleX=currentY*.7;}
  if(launchGlow!=null)launchGlow.Opacity=(.2+.16*(.5+.5*Math.Sin(t*1.6)))*force;
 }
 internal void StopMotion(){motionClosed=true;if(clock!=null){clock.Stop();clock.Tick-=Tick;}StateChanged-=MotionStateChanged;IsVisibleChanged-=MotionVisibleChanged;Activated-=MotionStateChanged;Deactivated-=MotionStateChanged;elapsed.Stop();hoverButtons.Clear();}
 internal void SetMotion(int level){MotionLevel=Math.Max(0,Math.Min(2,level));Model.MotionLevel=MotionLevel;ConfigureMotion();SetNotice(MotionLevel==0?"动态效果已关闭":MotionLevel==1?"轻柔动效 · 最小化时暂停":"丰富动效 · 最小化时暂停");}
 void HookHover(Button b){var translate=new TranslateTransform();b.RenderTransform=translate;hoverButtons.Add(b);
  b.MouseEnter+=delegate{if(EffectiveMotion)translate.BeginAnimation(TranslateTransform.XProperty,new DoubleAnimation(0,3,TimeSpan.FromMilliseconds(150)){FillBehavior=FillBehavior.HoldEnd});};
  b.MouseLeave+=delegate{if(EffectiveMotion)translate.BeginAnimation(TranslateTransform.XProperty,new DoubleAnimation(translate.X,0,TimeSpan.FromMilliseconds(200)){FillBehavior=FillBehavior.Stop});else translate.BeginAnimation(TranslateTransform.XProperty,null);};
 }
 FrameworkElement Cover(double height,bool poster=false){var p=Picture("dod-logo.png",height*.8);var b=new Border{Child=p,Padding=new Thickness(12),VerticalAlignment=VerticalAlignment.Center,HorizontalAlignment=HorizontalAlignment.Center,RenderTransformOrigin=new Point(.5,.55)};
  var transforms=new TransformGroup();coverRotate=new RotateTransform();coverTranslate=new TranslateTransform();coverSkew=new SkewTransform();transforms.Children.Add(coverSkew);transforms.Children.Add(coverRotate);transforms.Children.Add(coverTranslate);b.RenderTransform=transforms;
  if(!Contrast)b.Effect=new DropShadowEffect{BlurRadius=28,ShadowDepth=16,Opacity=.42,Color=Colors.Black};
  b.MouseMove+=delegate(object sender,MouseEventArgs e){if(!EffectiveMotion)return;var pos=e.GetPosition(b);targetX=(pos.X/Math.Max(1,b.ActualWidth)-.5)*2;targetY=(pos.Y/Math.Max(1,b.ActualHeight)-.5)*2;};b.MouseLeave+=delegate{targetX=targetY=0;};
  CoverView=b;return b;
 }
}
