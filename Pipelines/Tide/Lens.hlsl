// Tank-local optical model. Each primary ray intersects the actual FLIP isodensity surface.
// A second segment tracks internal transmission, foam and total internal reflection.
struct TideLens
{
    float4 hull;
    float2 heading;
    float mode;
    float2 rotate(float2 v,float a)
    {
        return float2(v.x*cos(a)-v.y*sin(a),v.x*sin(a)+v.y*cos(a));
    }
    float4 tap(Texture2D tex,SamplerState samp,float2 p,float z)
    {
        float y=floor(z*.1);
        float2 tile=float2(z-10*y,y);
        return Texture2DSampleLevel(tex,samp,(tile+p)*float2(.1,.125),0);
    }
    float4 field(Texture2D tex,SamplerState samp,float3 p)
    {
        p=clamp(p*2.,.501,float3(159.499,79.499,79.499));
        float2 xy=p.xy/float2(160,80);
        float z=p.z-.5;
        float4 a=tap(tex,samp,xy,floor(z));
        float4 b=tap(tex,samp,xy,floor(z)+1);
        return lerp(a,b,frac(z));
    }
    float2 bounds(float3 p,float3 d,float3 lo,float3 hi)
    {
        float3 inv=1./(d+lerp(-1.,1.,step(0.,d))*.000001);
        float3 a=(lo-p)*inv,b=(hi-p)*inv;
        float3 f=min(a,b),g=max(a,b);
        return float2(max(f.x,max(f.y,f.z)),min(g.x,min(g.y,g.z)));
    }
    float3 faceN(float3 p,float3 r)
    {
        float3 a=abs(p)/r;
        return sign(p)*(a.x>=max(a.y,a.z)?float3(1,0,0):a.y>=a.z?float3(0,1,0):float3(0,0,1));
    }
    float hash(float3 p)
    {
        uint3 q=asuint(int3(floor(p)));
        uint u=q.x*1973u+q.y*9277u+q.z*26699u;
        u^=u>>16;u*=0x7feb352du;u^=u>>15;u*=0x846ca68bu;u^=u>>16;
        return (u>>8)/16777216.;
    }
    float rim(float3 p,float3 d,float3 halfSize)
    {
        float t=10000;
        [unroll]for(int k=0;k<12;k++)
        {
            float3 along=k<4?float3(1,0,0):k<8?float3(0,1,0):float3(0,0,1);
            float2 signs=float2((k&1)?-1:1,(k&2)?-1:1);
            float3 mid=halfSize*(along.yzx*signs.x+along.zxy*signs.y);
            float3 extent=halfSize*along+.239;
            float2 h=bounds(p-mid,d,-extent,extent);
            if(h.x<h.y && h.x>0)t=min(t,h.x);
        }
        return t;
    }
    float3 studio(float3 p,float3 d)
    {
        float3 tone=lerp(float3(.32,.29,.285),float3(.91,.568,.236),smoothstep(-.237,-.226,d.z+.002*p.z));
        tone*=.86+.16*d.x;
        float3 result=lerp(tone,float3(.18,.33,.5),smoothstep(.12,.6,d.z));
        if(d.z<-.01 && mode<.5)
        {
            float2 q=p.xy+d.xy*(-14-p.z)/d.z-float2(40,20);
            float shadow=(1.-smoothstep(-2.,5.,max(abs(q.x-25)-39,abs(q.y-15)-19)));
            result*=1.-.82*shadow;
            result*=1.-.26*exp(-dot(q,q)*.0008);
        }
        return mode>.5?float3(.045,.088,.093):result;
    }
    float noise3(float3 v)
    {
        float3 p=floor(v),w=smoothstep(0.,1.,frac(v));
        float2 k;
        [unroll]for(int i=0;i<=1;i++)
        {
            float3 z=p+float3(0,0,i);
            k[i]=lerp(lerp(hash(z),hash(z+float3(1,0,0)),w.x),
                      lerp(hash(z+float3(0,1,0)),hash(z+float3(1,1,0)),w.x),w.y);
        }
        return lerp(k.x,k.y,w.z);
    }
    float3 sky(float3 d)
    {
        float3 col=lerp(float3(.055,.095,.13),float3(.54,.8,1.),saturate(d.z*.9+.28));
        float3 sun=normalize(float3(-.53,-.33,1.));
        float s=saturate(dot(sun,d));
        float lamp=1.-smoothstep(.02,.105,max(abs(d.x-.19)-.6,abs(d.y-.62)-.055));
        float strip=1.-smoothstep(.055,.17,abs(d.x+.69));
        return col+float3(1,.94,.78)*((mode>.5?4.:13.)*pow(s,150)+1.3*pow(s,15))+
            (lamp*(mode>.5?.36:2.85)+strip*.46)*smoothstep(.1,.35,d.z);
    }
    // Return distance to the first solid inside the tank. The hull follows a GPU rigid-body state.
    float objectHit(float3 p,float3 d,float lim,out float3 n,out float tag)
    {
        n=0;tag=0;
        if(d.z<-.0001 && p.z>=0 && -p.z/d.z<lim+.002)
        {
            lim=-p.z/d.z;tag=1;n=float3(0,0,1);
        }
        [unroll]for(int i=0;i<3;i++)
        {
            float3 center=i==2?float3(40,20,-.54):float3(i==0?32:50,20,17);
            float3 r=i==2?float3(40,20,.54):float3(2,2,17);
            float3 q=p-center,v=d;
            if(mode>.5)
            {
                float3 b=p-hull.xyz;
                float2 side=float2(-heading.y,heading.x);
                q=float3(dot(b.xy,heading),dot(b.xy,side),b.z);
                v=float3(dot(d.xy,heading),dot(d.xy,side),d.z);
                q-=i==0?float3(-.4,0,-.1):i==1?float3(-.6,0,1.05):float3(-1,0,1.94);
                r=i==0?float3(5.75,1.95,.83):i==1?float3(2.55,1.35,.58):float3(1.42,1.08,.38);
            }
            float2 t=bounds(q,v,-r,r);
            float3 wedgeN=0;
            if(mode>.5 && i==0)
            {
                [unroll]for(int j=0;j<2;j++)
                {
                    float3 cut=float3(.46,j==0?-1:1,-.13);
                    float c=dot(cut,v);
                    float s=(2.67-dot(q,cut))/(c+.000001);
                    if(c>0)t.y=min(t.y,s);
                    else if(s>t.x){t.x=s;wedgeN=normalize(cut);}
                }
            }
            if(t.x>=-.001 && t.x<t.y && t.x<lim)
            {
                lim=max(0.,t.x);n=wedgeN.x>0?wedgeN:faceN(q+lim*v,r);
                tag=i==2?1:2+i;
                if(mode>.5)
                {
                    n.xy=heading*n.x+float2(-heading.y,heading.x)*n.y;
                    tag=4+i;
                }
            }
        }
        return lim;
    }
    float3 pigment(Texture2D tex,SamplerState samp,float3 p,float3 n,float tag,float caustic)
    {
        float3 sun=normalize(float3(-.53,-.33,1.));
        float3 base=tag==2?float3(.89,.8,.64):float3(.19,.42,.58);
        if(tag==1)
        {
            float2 q=p.xy*.25;
            float2 gap=abs(frac(q)-.5);
            float seam=smoothstep(.464,.498,max(gap.x,gap.y));
            float tile=frac((floor(q.x)+floor(q.y))*.5)*2.;
            base=lerp(float3(.52,.60,.62),float3(.91,.85,.73),tile);
            base*=1.-.31*seam;
            base*=.95+.1*hash(float3(floor(q),0));
            if(mode>.5)base=float3(.12,.196,.089)*(.79+.44*noise3(p*.32));
        }
        if(tag>=4)base=tag==4?float3(.97,.108,.024):tag==5?float3(.97,.87,.64):float3(.016,.055,.083);
        if(tag==4)
        {
            float2 d=p.xy-hull.xy;
            float along=dot(d,heading),abeam=dot(d,float2(-heading.y,heading.x));
            if(along>1.82 && abs(abeam)<1.38-.29*(along-1.82))base=float3(.94,.86,.65);
            if(along<-3.46 && along>-3.91)base=float3(1,.86,.64);
        }
        float shade=1;
        [unroll]for(int i=0;i<2;i++)
        {
            float3 ctr=float3(i?50:32,20,17);
            float2 s=bounds(p+.03*sun-ctr,sun,-float3(2,2,17),float3(2,2,17));
            if(mode<.5 && s.x<s.y && s.x>=0) shade=.22;
        }
        if(mode>.5)shade=1.-.7*exp(-dot(p.xy-hull.xy-3,p.xy-hull.xy-3)*.05)*step(tag,1.);
        float2 uv=clamp(p.xy/float2(80,40),.01,.99);
        float power=Texture2DSampleLevel(tex,samp,uv,0).r;
        float3 light=float3(.94,.99,1.)*(.22+shade*saturate(dot(sun,n))*.81);
        light+=float3(.88,1.,1.)*shade*caustic*(mode>.5?.45:1.)*min(4.,max(0.,power-.75))*exp(-p.z*.087)*1.26;
        return base*light;
    }
    float3 absorption(float3 col,float len)
    {
        float3 k=mode>.5?float3(.188,.108,.128):float3(.09,.028,.02);
        float3 deep=mode>.5?float3(.009,.061,.054):float3(.003,.099,.148);
        return lerp(deep,col,exp(-k*len));
    }
    float3 normalAt(Texture2D tex,SamplerState samp,float3 p,float t)
    {
        float3 s=0;
        [unroll]for(int i=0;i<3;i++)
        {
            float3 h=i==0?float3(1,0,0):i==1?float3(0,1,0):float3(0,0,1);
            s[i]=field(tex,samp,p-h*.45).x-field(tex,samp,p+h*.45).x;
            s[i]+=.68*(field(tex,samp,p-h*.91).x-field(tex,samp,p+h*.91).x);
        }
        float3 wind=p*1.73+float3(.42,.34,0)*t;
        float3 detail=float3(noise3(wind),noise3(wind.yzx-1.3),noise3(wind.zxy+4.))-.5;
        detail=detail*5.2+sin(p.zxy*7.2+p.xyz*4.-t*4.03)*.29;
        return normalize(s+detail*(mode>.5?.062:.044)+float3(0,0,.0001));
    }
};
TideLens L;
L.mode=Boat;
L.hull=Texture2DSampleLevel(Flux,FluxSampler,float2(.5/480.,.5/240.),0);
L.heading=float2(cos(L.hull.w),sin(L.hull.w));
float3 halfBox=float3(40,20,20);
float3 cam=Cam.yxz*.1;
float3 view=-normalize(Eye.yxz);
// A close dolly moves the optical centre below the waterline.
float zoom=length(cam);
if(zoom<38.)
{
    cam=normalize(float3(cam.xy,.001))*min(17.,zoom);
    cam.z=-16.;
    float2 axis=normalize(-cam.xy);
    float2 proj=float2(dot(view.xy,axis),view.z);
    float2 up=L.rotate(proj,atan2(normalize(Cam).z,length(normalize(Cam).xy))*.55+.17);
    view.xy+=axis*(up.x-proj.x);
    view.z=up.y;
}
else if(Boat>.5)cam.z-=11.;
float3 bg=L.studio(cam+halfBox,view);
if(Boat<.5 && zoom>42)
{
    float2 stand=L.bounds(cam,view,float3(-4,-4,-36),float3(4,4,-18));
    if(stand.x<stand.y)
    {
        float3 h=cam+view*stand.x;
        bg=float3(.026,.038,.057)+.05*smoothstep(2.8,3.,abs(h.x));
        if(abs(h.x)<.65) bg+=.122;
    }
}
cam.xz=L.rotate(cam.xz,-Tilt);
view.xz=L.rotate(view.xz,-Tilt);
cam+=halfBox;
float2 hit=L.bounds(cam,view,0,2.*halfBox);
float railT=Boat>.5?10000:L.rim(cam-halfBox,view,halfBox);
float3 rail=float3(.019,.024,.034)+float3(.083,.095,.114)*smoothstep(19.87,20.2,cam.z-20.+view.z*railT);
if(railT<9999 && (railT<hit.x+.5 || hit.x>=hit.y)) return rail;
if(hit.x>=hit.y || hit.y<=0)return bg;
float3 origin=cam+view*max(0.,hit.x);
float3 wall=L.faceN(origin-halfBox,halfBox);
float3 edge=halfBox-abs(origin-halfBox);
float bar=min(max(edge.x,edge.y),min(max(edge.y,edge.z),max(edge.x,edge.z)));
float3 steel=float3(.021,.033,.046)+.046*wall.z*wall.z;
if(Boat<.5 && hit.x>=0 && bar<.34)return steel+float3(.13,.18,.2)*smoothstep(.22,.34,bar);
float4 first=L.field(Liquid,LiquidSampler,origin);
bool wet=first.x>.39;
float3 dir=view;
float glint=0;
if(hit.x>0 && abs(wall.z)<.5)
{
    glint=.012+.12*pow(1.-abs(dot(wall,view)),5.);
    if(wet)dir=refract(view,wall,.7502);
}
float3 result=0, trans=1;
float3 p=origin;
float3 sun=normalize(float3(-.53,-.33,1.));
[loop]for(int bounce=0;bounce<3;bounce++)
{
    float farT=max(.001,L.bounds(p,dir,0,2.*halfBox).y);
    float3 n;
    float tag;
    float lim=L.objectHit(p,dir,farT,n,tag);
    float t=.025,prev=0,foam=0;
    float4 water=0;
    bool crossed=false;
    [loop]for(int s=0;s<164 && t<lim;s++)
    {
        float3 q=p+t*dir;
        water=L.field(Liquid,LiquidSampler,q);
        if((water.x>.39)!=wet){crossed=true;break;}
        float grain=L.hash(q*9.1);
        if(wet)
            foam+=water.y*water.y*(.042+.19*grain)*saturate(water.x*2.);
        else
            foam+=smoothstep(.16,.61,water.z)*smoothstep(.48,.985,grain)*.76;
        prev=t;
        t+=(abs(water.x-.39)>.28?.73:.34);
    }
    float3 at=p+min(t,lim)*dir;
    if(crossed)
    {
        [unroll]for(int b=0;b<5;b++)
        {
            float mid=(t+prev)*.5;
            if((L.field(Liquid,LiquidSampler,p+mid*dir).x>.39)!=wet)t=mid; else prev=mid;
        }
        at=p+t*dir;
        water=L.field(Liquid,LiquidSampler,at);
        n=L.normalAt(Liquid,LiquidSampler,at,Clock);
        n=dot(n,dir)>0?-n:n;
        float grain=L.hash(at*13.7);
        float fizz=L.noise3(at*2.6+Clock*.32)*.72+L.noise3(at*6.-Clock*.4)*.28;
        float whitecap=saturate(water.y*1.18+.36*water.w-.14+(fizz-.5)*1.03*saturate(water.y*4.));
        foam+=whitecap*whitecap*(.18+grain*3.1);
    }
    float3 bubbleColor=lerp(float3(.54,.8,.92),float3(1.31,1.46,1.5),saturate(.68+dot(n,sun)*.36));
    float opacity=1.-exp(-foam*White);
    result+=trans*opacity*bubbleColor;
    trans*=1.-opacity;
    if(wet)
    {
        float travel=min(t,lim);
        result+=trans*L.absorption(0,travel);
        trans*=L.absorption(1,travel)-L.absorption(0,travel);
    }
    if(!crossed)
    {
        if(tag>0) result+=trans*L.pigment(Flux,FluxSampler,at,n,tag,Caustic);
        else
        {
            float3 rim=halfBox-abs(at-halfBox);
            float corner=min(max(rim.x,rim.y),min(max(rim.y,rim.z),max(rim.x,rim.z)));
            float3 beyond=bounce==0?bg:L.studio(at,dir);
            if(bounce==0 && railT<9999)beyond=rail;
            if(wet)beyond=lerp(float3(.003,.09,.155),L.sky(dir),.105);
            result+=trans*lerp(steel,beyond,max(Boat,smoothstep(.22,.34,corner)));
        }
        break;
    }
    float3 bent=refract(dir,n,wet?1.333:.7502);
    float3 mirror=reflect(dir,n);
    bool total=dot(bent,bent)<.1;
    float fres=.039+.961*pow(1.-saturate(-dot(n,dir)),5.);
    if(!total)
    {
        float3 reflected=L.sky(mirror)*(Boat>.5?.82:1.22);
        float3 rn;
        float surface;
        float range=L.objectHit(at+.05*mirror,mirror,90.,rn,surface);
        if(surface>0)reflected=L.pigment(Flux,FluxSampler,at+mirror*(range+.05),rn,surface,Caustic);
        result+=trans*fres*reflected;
        trans*=1.-fres;
        wet=!wet;
    }
    dir=total?mirror:bent;
    p=at+dir*.081;
    if(bounce==2)result+=trans*(wet?float3(.033,.21,.255):L.sky(dir));
    if(max(trans.x,max(trans.y,trans.z))<.008)break;
}
return max(.0001,result+glint*float3(.49,.79,.95));
