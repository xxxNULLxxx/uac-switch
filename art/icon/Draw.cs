// UAC Switch. Original icon family, generated from a mirrored cubic contour
// and analytic glyphs. To regenerate all four files, run from this folder in PowerShell.
// & "$env:WINDIR\Microsoft.NET\Framework64\v4.0.30319\csc.exe" /nologo /optimize+ /r:System.Drawing.dll Draw.cs
// .\Draw.exe ..
using System;
using System.IO;
using System.Drawing;
using System.Drawing.Imaging;
using System.Collections.Generic;
using System.Runtime.InteropServices;

internal static class Draw {
    static readonly int[] Sizes = {16,20,24,28,32,40,48,64,80,96,128,256};
    static readonly string[] Names = {"app","off","on","pending"};

    struct Ink {
        public double r,g,b;
        public Ink(int c) { r = c >> 16; g = (c >> 8) & 255; b = c & 255; }
        public Ink(double r,double g,double b) { this.r=r; this.g=g; this.b=b; }
        public Ink Mix(Ink to, double t) {
            t=Clamp(t);
            return new Ink(r+(to.r-r)*t,g+(to.g-g)*t,b+(to.b-b)*t);
        }
        public static implicit operator Ink(int rgb) {return new Ink(rgb);}
    }
    static double Clamp(double t) {return Math.Min(1,Math.Max(0,t));}
    static double Ease(double t) {t=Clamp(t);return t*t*(3-2*t);}
    static double Square(double t) {return t*t;}
    static double Length(double x,double y) {return Math.Sqrt(x*x+y*y);}
    static double Line2(double x,double y,double x0,double y0,double x1,double y1) {
        double dx=x1-x0,dy=y1-y0;
        double u=Clamp(((x-x0)*dx+(y-y0)*dy)/(dx*dx+dy*dy));
        return Square(x-x0-u*dx)+Square(y-y0-u*dy);
    }
    static double Cubic(double p0,double p1,double p2,double p3,double t) {
        double s = 1-t;
        return p0*s*s*s + 3*p1*t*s*s + 3*p2*t*t*s + p3*t*t*t;
    }

    // Coordinates use the full canvas as the unit. Positive distance is inward.
    // Flatten only the right half and cache a narrow band for edge shading.
    sealed class Shield {
        int size;
        double[] edge,dist;
        double x,y,sx,sy,top;
        public Shield(int n,int width) {
            size=width;
            edge=new double[size];
            dist=new double[size*size/2];
            for(int i=0;i<dist.Length;i++) dist[i]=Square(.06);
            double inset = n==16 ? 1.0/16 : n==20 ? 1.15/20 : n==24 ? 1.6/24 : n==28 ? 2.0/28 : n==32 ? 2.0/32 : .075;
            sx=(.5-inset)/.425;
            top = n<=20 ? .012 : n<=32 ? .021 : .03;
            sy=(1-2*top)/.94;
            x=.5; y=top;
            Curve(.535,.030, .554,.046, .596,.066);
            Curve(.678,.105, .760,.139, .856,.167);
            Curve(.898,.179, .925,.205, .925,.256);
            Curve(.925,.310, .925,.355, .925,.423);
            Curve(.925,.667, .768,.857, .543,.960);
            Curve(.529,.9664,.516,.970, .500,.970);
        }
        void Curve(double a,double b,double c,double d,double e,double f) {
            double x0=x,y0=y;
            for(int i=1;i<=32;i++) {
                double t=i/32.0;
                double px=Cubic(x0,.5+sx*(a-.5),.5+sx*(c-.5),.5+sx*(e-.5),t);
                double py=Cubic(y0,top+sy*(b-.03),top+sy*(d-.03),top+sy*(f-.03),t);
                int left=Math.Max(size/2,(int)((Math.Min(x,px)-.06)*size));
                int right=Math.Min(size-1,(int)((Math.Max(x,px)+.06)*size));
                int bottom=Math.Min(size-1,(int)((py+.06)*size));
                for(int row=Math.Max(0,(int)((y-.06)*size));row<=bottom;row++) {
                    double v=(row+.5)/size;
                    if(v>=y && v<py) edge[row]=x+(px-x)*(v-y)/(py-y);
                    int k=row*size/2+left-size/2;
                    for(int col=left;col<=right;col++,k++) {
                        double ds=Line2((col+.5)/size,v,x,y,px,py);
                        if(ds<dist[k]) dist[k]=ds;
                    }
                }
                x=px; y=py;
            }
        }
        public double At(int i,int j) {
            i=Math.Max(i,size-1-i);
            if((i+.5)/size>edge[j]) return -1;
            return Math.Sqrt(dist[j*size/2+i-size/2]);
        }
    }
    sealed class Palette {
        public Ink topLeft,topRight,left,right,toe,side,glow,shadow,baseColor;
        public Palette(int a,int b,int c,int d,int e,int f,int g,int h,int i) {
            topLeft=a; topRight=b; left=c; right=d; toe=e; side=f; glow=g; shadow=h; baseColor=i;
        }
    }
    static readonly Palette Azure=new Palette(0x44dfff,0x1284ff,0x0676f9,0x2343df,0x1021b7,0x091790,0x77e9ff,0x00145b,0xa5d8ff);
    static readonly Palette Ember=new Palette(0xffd34c,0xffa80e,0xff7e00,0xf05204,0xe73503,0xb62903,0xffeb7a,0x942301,0xffd591);
    static readonly Palette Jade =new Palette(0x44efd6,0x03cb91,0x00ac84,0x00886e,0x00675e,0x00504d,0x91ffdc,0x003933,0xaefbea);
    static readonly Ink White=0xffffff;
    static Ink Body(Palette p,int n,double x,double y,double edge) {
        double left=1-Ease((x-.5)/.008+.5);
        double gradient=Ease(.90*y+.16*x+.025);
        Ink face=p.topRight.Mix(p.topLeft,left).Mix(p.right.Mix(p.left,left),gradient);
        face=face.Mix(p.toe,.9*Ease((y-.49)/.53));
        face=face.Mix(p.glow,.17*Ease(1-Length((x-.32)*2.2,(y-.21)*1.9)));
        if(n<=24) return face.Mix(p.side,.18*Clamp((.030-edge)/.030));
        // A narrow rounded lip, tapering into a darker lower bevel.
        double light=Clamp(1.08-y*1.18+.43*(.5-x));
        double amount=Clamp((n-24)/32.0);
        face=face.Mix(p.side,.17*amount*Ease((Math.Abs(x-.5)-.10)/.45));
        face=face.Mix(p.glow,.095*amount*Ease(1-Math.Abs(x-.5)/.16)*left);
        double lip=.009+.014*amount;
        Ink rim=p.side.Mix(p.glow,light*light);
        rim=rim.Mix(face,.37);
        rim=rim.Mix(White,light*.51*Ease(1-Math.Abs(edge-.006)/.009));
        rim=rim.Mix(p.glow,.33*Ease((edge-.010)/.011)*amount);
        return rim.Mix(face,.15*(1-amount)+Ease((edge-lip)/.008));
    }

    // Each small size fits the track to whole pixels. Its right cap and the
    // knob share an exact centre, leaving a readable ring on the smallest ICO.
    sealed class Glyph {
        int kind;
        Palette p;
        double w,h,y0,knob,extra,handX,handRadius;
        public Glyph(int kind,Palette p,int n) {
            this.kind=kind; this.p=p;
            extra=Clamp((40.0-n)/24);
            switch(n) {
                case 16: w=10; h=6; y0=7; knob=2; break;
                case 20: w=12; h=7; y0=8.5; knob=2.5; break;
                case 24: w=14; h=8; y0=11; knob=2.8; break;
                case 28: w=16; h=9; y0=12.5; knob=3.1; break;
                case 32: w=18; h=10; y0=14; knob=3.5; break;
                case 40: w=22; h=11; y0=17.5; knob=3.9; break;
                case 48: w=26; h=13; y0=21.5; knob=4.6; break;
                default: w=.526*n; h=.274*n; y0=.445*n; knob=.096*n; break;
            }
            if(kind==1) {
                w=2*Math.Round(n*(.23+.023*extra));
                h=Math.Round(n*(.102+.025*extra));
                y0=Math.Round(.445*n-h*.5)+h*.5;
            }
            if(kind==3) {
                w=2*Math.Round(n*(.209+.045*extra));
                h=w; y0=Math.Round(n*.445);
                handX=n<=20 ? -.5/n : 0;
                handRadius=n==16 ? .58/n : n==20 ? .65/n : n<=28 ? .92/n :
                    n<=40 ? 1.0/n : .053*w/n;
            }
            w/=n; h/=n; y0/=n; knob/=n;
        }
        double Shape(double x,double y) {
            if(kind==2) {
                double ax=.196+.019*extra;
                return Math.Sqrt(Math.Min(Line2(x,y,-ax,-.002,-.055,ax-.055),
                    Line2(x,y,-.055,ax-.055,ax,-.110-.019*extra)))-(.048+.016*extra);
            }
            return Length(Math.Max(0,Math.Abs(x)-(w-h)*.5),y)-h*.5;
        }
        public Ink Paint(Ink face,double x,double y) {
            x-=.5; y-=y0;
            double d=Shape(x,y);
            if(d>.15) return face;
            if(d>0) {
                double blur=Shape(x-.005,y-.024);
                double ambient=Clamp(1-d/.076);
                double contact=Ease(1-Math.Max(0,blur)/.044);
                face=face.Mix(p.shadow,.13*ambient*ambient+.27*contact);
                if(extra<.9 && Shape(x,y-.012*(1-extra))<=0) return p.baseColor;
                return face;
            }
            Ink paper=White.Mix(p.baseColor,.23*Ease((y+.046)/.213)*(1-extra));
            if(kind==3) {
                double r=w*.5;
                double hands=Math.Min(Line2(x,y,handX,-.57*r,handX,0),Line2(x,y,handX,0,.406*r,.246*r));
                if(hands<Square(handRadius)) return Azure.toe;
            }
            if(kind!=0) return paper;
            double u=x-(w-h)*.5;
            double radius=Length(u,y);
            if(radius<knob) {
                Ink dot=Azure.left.Mix(Azure.toe,Clamp(.56+.25*(u/knob)+.54*(y/knob)));
                return dot.Mix(Azure.topLeft,.18*Ease(1-Length(u/knob+.45,y/knob+.7)));
            }
            double drop=Length(u,y-.008)-knob;
            return paper.Mix(Azure.right,.33*(1-extra)*Ease(1-drop/.026));
        }
    }

    static byte Byte(double f) {return (byte)Math.Min(255,Math.Round(f));}
    static byte[] Render(int kind,Shield shape,int n,int samples) {
        int width=n*samples;
        Palette p=kind==1 ? Ember : kind==2 ? Jade : Azure;
        Glyph glyph=new Glyph(kind,p,n);
        byte[] data=new byte[n*n*4];
        for(int j=0;j<n;j++) for(int i=0;i<n;i++) {
            double a=0,r=0,g=0,b=0;
            for(int dy=0;dy<samples;dy++) for(int dx=0;dx<samples;dx++) {
                int col=i*samples+dx,row=j*samples+dy;
                double edge=shape.At(col,row);
                if(edge<0) continue;
                double x=(col+.5)/width,y=(row+.5)/width;
                Ink color=glyph.Paint(Body(p,n,x,y,edge),x,y);
                r+=color.r; g+=color.g; b+=color.b; a++;
            }
            if(a==0) continue;
            int k=(j*n+i)*4;
            data[k]=Byte(b/a);data[k+1]=Byte(g/a);data[k+2]=Byte(r/a);
            data[k+3]=Byte(255*a/(samples*samples));
        }
        return data;
    }
    static byte[] Encode(byte[] data,int n) {
        using(var stream=new MemoryStream()) {
            if(n>=64) {
                using(var bitmap=new Bitmap(n,n,PixelFormat.Format32bppArgb)) {
                    var pixels=bitmap.LockBits(new Rectangle(0,0,n,n),ImageLockMode.WriteOnly,PixelFormat.Format32bppArgb);
                    Marshal.Copy(data,0,pixels.Scan0,data.Length);
                    bitmap.UnlockBits(pixels);
                    bitmap.Save(stream,ImageFormat.Png);
                }
            } else {
                using(var w=new BinaryWriter(stream)) {
                    w.Write(40);w.Write(n);w.Write(2*n);w.Write((short)1);w.Write((short)32);
                    w.Write(0);w.Write(data.Length);w.Write(0);w.Write(0);w.Write(0);w.Write(0);
                    for(int j=n-1;j>=0;j--) w.Write(data,j*n*4,n*4);
                    int stride=(n+31)/32*4;
                    byte[] mask=new byte[n*stride];
                    for(int j=0;j<n;j++) for(int i=0;i<n;i++)
                        if(data[(j*n+i)*4+3]==0) mask[(n-1-j)*stride+i/8]|=(byte)(128>>(i%8));
                    w.Write(mask);
                }
            }
            return stream.ToArray();
        }
    }
    static void WriteIcon(string path,List<byte[]> images) {
        using(var w=new BinaryWriter(File.Create(path))) {
            w.Write((short)0);w.Write((short)1);w.Write((short)images.Count);
            int offset=6+16*images.Count;
            for(int i=0;i<images.Count;i++) {
                w.Write((byte)Sizes[i]);w.Write((byte)Sizes[i]);w.Write((short)0);
                w.Write((short)1);w.Write((short)32);w.Write(images[i].Length);w.Write(offset);
                offset+=images[i].Length;
            }
            foreach(byte[] frame in images) w.Write(frame);
        }
    }
    public static void Main(string[] args) {
        if(args.Length!=1) throw new ArgumentException("Provide an icon output directory.");
        Directory.CreateDirectory(args[0]);
        var groups=new List<byte[]>[Names.Length];
        for(int k=0;k<Names.Length;k++) groups[k]=new List<byte[]>();
        foreach(int n in Sizes) {
            int samples=n<=32 ? 16 : n<=64 ? 10 : n<=128 ? 8 : 6;
            var shield=new Shield(n,samples*n);
            for(int k=0;k<Names.Length;k++) groups[k].Add(Encode(Render(k,shield,n,samples),n));
        }
        for(int k=0;k<Names.Length;k++) WriteIcon(Path.Combine(args[0],Names[k]+".ico"),groups[k]);
    }
}
