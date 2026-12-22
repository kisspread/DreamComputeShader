#include "DreamCisternProps.h"
#include "ProceduralMeshComponent.h"

namespace DreamCisternProps
{
using FColorM = FLinearColor; // Linear base colour; alpha is the metallic channel.
const FColorM Iron(.048f,.065f,.071f,.64f);
const FColorM Seal(.015f,.022f,.025f,.02f);
const FColorM Steel(.29f,.342f,.365f,.73f);
const FColorM Rim(.57f,.60f,.62f,.79f);
const FColorM Paint(.026f,.175f,.178f,.22f);
const FColorM Dark(.019f,.071f,.080f,.24f);
const FColorM Ochre(.92f,.474f,.046f,.17f);
const FColorM White(.83f,.832f,.737f,.08f);
const FColorM Red(.73f,.042f,.016f,.15f);
const FColorM Brass(.54f,.304f,.098f,.67f);
const FVector X(1,0,0), Y(0,1,0), Z(0,0,1);

struct FProfile
{
    double Radius;
    double Height;
    FColorM Tint;
};

struct FBuilder
{
    FProcMeshSection Section;

    uint32 Vertex(const FVector& P, const FVector& N, const FVector& T, FColorM Tint, const FVector2D& UV)
    {
        const uint32 Index = Section.ProcVertexBuffer.AddDefaulted();
        auto& V = Section.ProcVertexBuffer[Index];
        V.Position = P;
        V.Normal = N;
        V.Tangent = FProcMeshTangent(T,false);
        V.Color = Tint.ToFColor(false);
        V.UV0 = UV;
        Section.SectionLocalBox += P;
        return Index;
    }

    // Input vertices run counterclockwise about the outward normal.
    void Quad(FVector A, FVector B, FVector C, FVector D, const FColorM& Tint)
    {
        const FVector T = (B-A).GetSafeNormal();
        const FVector N = T.Cross(D-A).GetSafeNormal();
        const uint32 I = Vertex(A,N,T,Tint,{0,0});
        Vertex(B,N,T,Tint,{1,0});
        Vertex(C,N,T,Tint,{1,1});
        Vertex(D,N,T,Tint,{0,1});
        Section.ProcIndexBuffer.Append({I,I+2,I+1,I,I+3,I+2});
    }

    void Panel(const FVector& P, const FVector& U, const FVector& V, const FColorM& Tint)
    {
        Quad(P-U-V,P+U-V,P+U+V,P-U+V,Tint);
    }

    // Half extents. Bevels are real faces, including all eight corner triangles.
    void Box(FVector Centre, FVector Half, const FColorM& Tint, double Bevel=0, FQuat Rotation=FQuat::Identity)
    {
        const FVector Axis[3]={Rotation.RotateVector(X),Rotation.RotateVector(Y),Rotation.RotateVector(Z)};
        const double B=FMath::Min(Bevel,.85*Half.GetMin());
        const FVector H=Half-FVector(B);
        for(int32 i=0;i<3;++i)
        {
            const int32 j=(i+1)%3, k=(i+2)%3;
            for(double Sign:{-1.,1.})
            {
                const FVector U=Axis[i]*Sign;
                Panel(Centre+U*Half[i],Axis[j]*(Sign*H[j]),Axis[k]*H[k],Tint);
                if (B<=0) continue;
                for(double Other:{-1.,1.})
                {
                    const FVector V=Axis[j]*Other;
                    const FVector W=Axis[k]*(Sign*Other*H[k]);
                    const FVector Edge=Centre+U*H[i]+V*H[j];
                    Quad(Edge+U*B-W,Edge+V*B-W,Edge+V*B+W,Edge+U*B+W,Tint);
                }
            }
        }
        if (B<=0) return;
        for(double A:{-1.,1.}) for(double D:{-1.,1.}) for(double E:{-1.,1.})
        {
            const FVector U=Axis[0]*A,V=Axis[1]*D,W=Axis[2]*E;
            const FVector Corner=Centre+U*H.X+V*H.Y+W*H.Z;
            const FVector N=(U+V+W).GetSafeNormal();
            const FVector T=(V-U).GetSafeNormal();
            const uint32 I=Vertex(Corner+U*B,N,T,Tint,{0,0});
            Vertex(Corner+V*B,N,T,Tint,{1,0});
            Vertex(Corner+W*B,N,T,Tint,{0,1});
            if (A*D*E>0) Section.ProcIndexBuffer.Append({I,I+2,I+1});
            else Section.ProcIndexBuffer.Append({I,I+1,I+2});
        }
    }

    // Trace from bottom to rim on the outside and back down the inside.
    void Turn(const TArray<FProfile>& Rows, int32 Sides, FVector Centre=FVector::ZeroVector,
              FVector Axis=Z, bool bWeather=false, bool bClosed=false)
    {
        const FQuat Rot=FQuat::FindBetweenNormals(Z,Axis);
        const uint32 Stride=Sides+1;
        const int32 End=Rows.Num()-1;
        for(int32 Row=0; Row<=End; ++Row)
        {
            const auto& Current=Rows[Row];
            const auto& Prev=Rows[Row ? Row-1 : (bClosed ? End-1 : 0)];
            const auto& Next=Rows[Row<End ? Row+1 : (bClosed ? 1 : End)];
            const FVector2D In(Current.Radius-Prev.Radius,Current.Height-Prev.Height);
            const FVector2D Out(Next.Radius-Current.Radius,Next.Height-Current.Height);
            const FVector2D Slope=(In.GetSafeNormal()+Out.GetSafeNormal()).GetSafeNormal();
            for(int32 Side=0; Side<=Sides; ++Side)
            {
                const double A=UE_DOUBLE_TWO_PI*(Side%Sides)/Sides;
                const FVector Radial(FMath::Cos(A),FMath::Sin(A),0);
                const FVector P=Centre+Rot.RotateVector(Radial*Current.Radius+Z*Current.Height);
                const FVector N=Rot.RotateVector(Radial*Slope.Y-Z*Slope.X);
                const FVector T=Rot.RotateVector(FVector(-Radial.Y,Radial.X,0));
                FColorM Color=Current.Tint;
                if (bWeather)
                {
                    const float Grain=FMath::PerlinNoise3D(P*FVector(.27,.3,.079));
                    const float Scale=1.f+.24f*Grain;
                    Color.R*=Scale; Color.G*=Scale; Color.B*=Scale;
                }
                const uint32 I=Vertex(P,N,T,Color,{double(Side)/Sides,double(Row)/End});
                if(!Row || !Side) continue;
                const uint32 L=I-Stride-1;
                if (Prev.Radius>0) Section.ProcIndexBuffer.Append({L,I-1,L+1});
                if (Current.Radius>0) Section.ProcIndexBuffer.Append({L+1,I-1,I});
            }
        }
    }

    void Bolt(FVector P, FVector Axis, double R=1.2)
    {
        Turn({{R,-.18,Iron},{R,.4*R,Steel},{.76*R,.62*R,Rim},{0,.62*R,Steel}},6,P,Axis);
    }

    void Hoop(FVector P, FVector Axis, double Major, double Minor, const FColorM& Tint, int32 Steps=32)
    {
        TArray<FProfile> Rows;
        for(int32 I=0;I<=8;++I)
        {
            const double Angle=UE_DOUBLE_TWO_PI*(I%8)/8;
            Rows.Add({Major+Minor*FMath::Cos(Angle),Minor*FMath::Sin(Angle),Tint});
        }
        Turn(Rows,Steps,P,Axis,false,true);
    }

    void Frame()
    {
        // Four cast feet on square foot plates. Centre locations agree with the flood grid.
        Box({0,0,41},{70,83,4},Dark,1.15);
        for(double A:{-1.,1.}) for(double B:{-1.,1.})
        {
            const FVector Foot(60*A,73*B,0);
            Box(Foot+Z*1.5,{10,10,1.5},Iron,.8);
            Box(Foot+Z*20,{6.4,6.4,17},Paint,.9);
            Box(Foot+Z*6.6,{7.2,7.2,2.5},Steel,.6);
            Box(Foot+Z*33.5,{8,8,4},Dark,.65);
            Box(Foot+Z*27.5,{6.65,6.65,1.75},Ochre);
            for (double S:{-1.,1.}) Bolt(Foot+FVector(S*7.6,7.6*B,3),Z,1.02);

            const FVector Post(65*A,78*B,125);
            Box(Post,{4.7,4.7,79},Paint,.9);
            Box(Post+Y*B*4.76,{2.3,.13,70},Dark);
            Box(Post+X*A*4.76,{.13,2.3,70},Dark);
            for(double Height:{53.,197.})
            {
                const FVector Collar(Post.X,Post.Y,Height);
                Box(Collar,{5.5,5.5,5.5},Dark,.8);
                Bolt(Collar+Y*(5.5*B),B*Y,1.6);
                Bolt(Collar+X*(5.5*A),A*X,1.6);
            }
            for(double Height:{68.,106.,144.,182.})
            {
                Bolt({Post.X,83*B,Height},Y*B,1.);
                Bolt({70*A,Post.Y,Height},X*A,1.);
            }
        }
        // Lower and upper clamping rails with a visible dark gasket.
        for(double Height:{46.,205.}) for(double Sign:{-1.,1.})
        {
            const double D=Height<100 ? 1. : -1.;
            Box({0,Sign*79.4,Height},{65,3.5,4.3},Paint,.65);
            Box({Sign*66.4,0,Height},{3.5,78,4.3},Paint,.65);
            Box({0,Sign*78,Height+4.7*D},{63,1.4,.67},Seal);
            Box({Sign*65,0,Height+4.7*D},{1.4,76,.67},Seal);
            Box({0,Sign*83,Height-2.3*D},{57,.2,.45},Rim);
            Box({Sign*70,0,Height-2.3*D},{.2,67,.45},Rim);
            for (double T:{-50.,-25.,0.,25.,50.})
            {
                Bolt({T,Sign*82.95,Height+1.2*D},Sign*Y);
                Bolt({Sign*69.95,T*1.25,Height+1.2*D},Sign*X);
            }
        }
        // Side rails bracing the raised base.
        for(double S:{-1.,1.})
            Box({60*S,0,15},{2.3,72,3.8},Dark,.45);
        Box({0,-73,15},{60,2.3,3.8},Dark,.45);
        Box({0,73,15},{60,2.3,3.8},Dark,.45);
        Box({0,75.4,15},{56,.12,1.1},Ochre);
    }

    void Gauge()
    {
        // The mobile water line remains visible beside the ticks. Long marks
        // every 20 cm, with contrasting low and high warning bands.
        Box({-48,79.75,124},{6,1.18,72},Steel,.35);
        Box({-48,81,124},{5.48,.18,71.55},Iron);
        for(int32 I=0;I<=28;++I)
        {
            const double H=53+I*5;
            const double Length=(I%4==0) ? 9.7 : (I%2==0 ? 6.5 : 4.5);
            const FColorM Tint=I<3 ? Red : (I>25 ? Ochre : White);
            Panel({-42.7-Length*.5,81.23,H},-X*(Length*.5),Z*(I%4==0 ? .68 : .32),Tint);
        }
        for(double H:{57.,189.}) Bolt({-51.4,81.2,H},Y,.8);
        for(double H:{85.,125.,165.}) Box({-48,79.4,H},{6.5,.85,1.5},Dark);
        // Enamel warning chevrons and a riveted number plate on the base skirt.
        Box({31,83.25,44},{16,.34,3.7},Iron,.28);
        for (int I=-2;I<=2;++I)
        {
            const FVector P(31+I*5,83.63,44);
            Quad(P+FVector(-2.6,0,-3),P+FVector(.7,0,3),
                 P+FVector(3.1,0,3),P+FVector(-.2,0,-3),Ochre);
        }
    }

    void Plumbing()
    {
        const FVector O(0,0,64);
        // A bolted tank penetration, valve barrel, reducer and rolled discharge lip.
        Turn({{8,64,Iron},{14,64,Dark},{14.8,65,Iron},{14.8,69,Steel},
              {14.1,70,Rim},{11,70,Steel},{10,71,Iron},{10,75,Steel},
              {11.2,76,Brass},{11.2,78,Brass},{10.9,79,Dark},
              {12,80,Paint},{13.5,84,Paint},{13.5,92,Paint},{12,96,Paint},
              {11.1,97,Dark},{11.1,98.7,Brass},{9.45,99,Steel},{9.45,106,Steel},
              {10.25,107,Steel},{10.25,110.9,Steel},{9.5,112,Rim},{8,112,Rim},
              {8,111,Iron},{8,104,Seal},{8,78,Seal},{0,78,Seal}},32,O,X,true);
        for(int i=0;i<8;++i)
        {
            const double Angle=UE_DOUBLE_TWO_PI*(i+.5)/8;
            Bolt({70,12.8*FMath::Cos(Angle),64+12.8*FMath::Sin(Angle)},X,1.28);
        }
        const FVector Pivot(88,0,64);
        Turn({{5.5,9,Paint},{5.5,13.5,Dark},{6,14,Brass},{6,16,Brass},
              {5.4,16.6,Steel},{3.1,16.6,Iron},{3.1,22,Steel}},16,Pivot,Y);
    }

    void Handwheel()
    {
        Hoop(FVector::ZeroVector,Y,15.45,1.55,Red,40);
        for(int i=0;i<6;++i)
        {
            const double Angle=UE_DOUBLE_TWO_PI*i/6;
            const FQuat Rot(Y,Angle);
            Box(Rot.RotateVector({9.35,0,0}),{6.1,1.12,1.07},Red,.3,Rot);
        }
        Turn({{0,-1.65,Iron},{3.8,-1.65,Red},{4.25,-1.25,Red},{4.25,1.34,Red},
              {3.7,1.95,Red},{0,1.95,Red}},20,FVector::ZeroVector,Y);
        Bolt(Y*2,Y,2.45);
        // A single yellow index tab makes wheel rotation legible.
        Box({15.25,1.3,0},{1.35,.46,1.83},Ochre,.27);
    }

    void Submit(UProceduralMeshComponent* Mesh, UMaterialInterface* Mat)
    {
        Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
        Mesh->SetProcMeshSection(0,Section);
        Mesh->SetMaterial(0,Mat);
    }
};
}

void BuildCisternTank(UProceduralMeshComponent* Body,UProceduralMeshComponent* Glass,
                      UProceduralMeshComponent* Valve,UMaterialInterface* MetalMat,UMaterialInterface* GlassMat)
{
    using namespace DreamCisternProps;
    if (!Body || !Glass || !Valve) return;
    FBuilder Shell;
    Shell.Frame();
    Shell.Gauge();
    Shell.Plumbing();
    Shell.Submit(Body,MetalMat);
    FBuilder Windows;
    for(double S:{-1.,1.})
    {
        Windows.Panel({S*65.55,0,125},Y*(76*S),Z*79,FColorM::White);
        Windows.Panel({0,S*78.55,125},-X*(63*S),Z*79,FColorM::White);
    }
    Windows.Submit(Glass,GlassMat);
    FBuilder Wheel;
    Wheel.Handwheel();
    Wheel.Submit(Valve,MetalMat);
}

void BuildCisternVessel(UProceduralMeshComponent* Body,UMaterialInterface* MetalMat,
                        double Radius,double Height,int32 Style)
{
    using namespace DreamCisternProps;
    if (!Body || Height<=4. || Radius<=5.) return;
    FBuilder Pot;
    const double R=Radius, H=Height;
    const double Inner=R-1.5;
    const double Foot=.75*Inner;
    const FColorM Enamel(.062f,.387f,.466f,.07f);
    const FColorM Copper(.555f,.181f,.067f,.54f);
    const FColorM Wall=Style==0 ? Steel : Style==1 ? Enamel : Style==2 ? Copper : Ochre;
    const FColorM Lip=Style==1 ? Dark : Style==3 ? White : Rim;
    const FColorM Inside=Style==3 || Style==1 ? White : Steel;
    const FColorM Accent=Style==0 ? Rim : Style==1 ? White : Style==2 ? Brass : Dark;
    // Interior dimensions match the model's fill-height function. The rolled lip,
    // recessed base and flattened profiles catch long ribbons of reflected light.
    Pot.Turn({
        {0,.35,Iron},{Foot-1,.35,Iron},{Foot-.6,0,Iron},{Foot+.24,0,Iron},
        {Foot+.76,.29,Wall},{Foot+1.26,1.04,Wall},{Foot+1.5,1.5,Wall},
        {Foot+1.65,1.99,Wall},{R-.32,H-2.62,Wall},{R-.16,H-2.27,Accent},
        {R-.08,H-1.94,Accent},{R-.06,H-1.71,Wall},{R-.06,H-1.24,Wall},
        {R,H-1.,Lip},{R,H-.49,Lip},{R-.37,H-.07,Lip},{R-.94,H,Lip},
        {Inner,H-.26,Lip},{Inner-.12,H-.8,Inside},{Foot+.22,2.06,Inside},
        {Foot,1.65,Inside},{Foot-.35,1.5,Inside},{0,1.5,Inside}},
        Style==0 ? 56 : 40,FVector::ZeroVector,Z,Style==0 || Style==2);

    if (Style==0 || Style==2)
    {
        const double HandleRadius=Style==0 ? 9.8 : 6.4;
        const double Wire=Style==0 ? 1.65 : 1.13;
        for (double Sign:{-1.,1.})
        {
            const FVector U=Y*Sign,V=-X*Sign;
            const FVector Centre=U*(R-1.15)+Z*(H*.77);
            for (double End:{-1.,1.})
            {
                const FVector Stud=Centre+V*(End*HandleRadius);
                Pot.Turn({{Wire*1.4,-2.,Iron},{Wire*1.6,-1.5,Iron},{Wire*1.6,.45,Steel},
                          {Wire*1.3,.95,Rim},{0,.95,Steel}},10,Stud,U);
            }
            // Half torus outside each vessel. Tangent and normal are evaluated
            // analytically to avoid kinks at the handle shoulders.
            constexpr int32 Around=8, ArcSteps=18;
            for (int32 A=0;A<=ArcSteps;++A)
            {
                const double Theta=UE_DOUBLE_PI*(double(A)/ArcSteps-.5);
                const FVector Radial=U*FMath::Cos(Theta)+V*FMath::Sin(Theta);
                const FVector Tangent=V*FMath::Cos(Theta)-U*FMath::Sin(Theta);
                const FVector Mid=Centre+HandleRadius*Radial;
                for (int32 B=0;B<=Around;++B)
                {
                    const double Phi=UE_DOUBLE_TWO_PI*(B%Around)/Around;
                    const FVector N=Radial*FMath::Cos(Phi)+Z*FMath::Sin(Phi);
                    const uint32 I=Pot.Vertex(Mid+Wire*N,N,Tangent,Style==2 ? Brass : Steel,
                                              {double(A)/ArcSteps,double(B)/Around});
                    if (!A || !B) continue;
                    const uint32 L=I-Around-2;
                    Pot.Section.ProcIndexBuffer.Append({L,L+1,I,I,I-1,L});
                }
            }
        }
    }
    Pot.Submit(Body,MetalMat);
}

void BuildCisternTray(UProceduralMeshComponent* Body,UMaterialInterface* MetalMat)
{
    using namespace DreamCisternProps;
    if (!Body) return;
    FBuilder Tray;
    const FColorM Aggregate(.257f,.248f,.214f,.01f);
    const FColorM Band(.081f,.101f,.108f,.43f);
    for (int i=0;i<4;++i)
    {
        const FQuat Rotation(Z,i*UE_DOUBLE_HALF_PI);
        const FVector Along=Rotation.RotateVector(X), Out=Rotation.RotateVector(Y);
        const double Half=(i%2) ? 200 : 332;
        const double Edge=(i%2) ? 320 : 200;
        const FVector Centre=Out*(Edge+6);
        Tray.Box(Centre+Z*9.2,{Half,6,9.2},Aggregate,1.05,Rotation);
        Tray.Box(Centre+Z*18.84,{Half,6.18,1.16},Band,.41,Rotation);
        Tray.Panel(Centre-Out*4.65+Z*20.04,Along*(Half-1.1),Out*.36,Steel);
        for (double Sign:{-1.,1.})
        {
            const FVector Stop=Centre+Along*(Sign*(Half-31.))+Z*20.08;
            for(int32 Stripe=-2; Stripe<=2; ++Stripe)
            {
                const FVector P=Stop+Along*(Stripe*8.);
                Tray.Quad(P-4*Along-3.55*Out,P+.24*Along-3.55*Out,
                          P+4*Along+3.55*Out,P-.24*Along+3.55*Out,Ochre);
            }
        }
        // Little steel joiner strips straddle the curb at regular intervals.
        const int32 Count=(i%2) ? 4 : 6;
        for(int k=0;k<Count;++k)
        {
            const FVector Joint=Centre+Along*((2.*k+1-Count)*(Half-7)/Count);
            Tray.Box(Joint+Z*19.55,{3.9,6.28,.57},Iron,.29,Rotation);
            Tray.Bolt(Joint+Z*20.02,Z,1.1);
            Tray.Box(Joint-Out*6.06+Z*10,{2.45,.2,8.7},Band,0,Rotation);
        }
    }

    const FVector Drain(273,-142,.4);
    Tray.Box(Drain-Z*.21,{23.,18.,.16},Iron,.11);
    Tray.Panel(Drain-Z*.035,21.5*X,16.5*Y,Seal);
    for(double A:{-1.,1.})
    {
        Tray.Box(Drain+X*(A*22.1),{.9,18,.27},Steel,.17);
        Tray.Box(Drain+Y*(A*17.1),{21.2,.9,.27},Steel,.17);
        for (double B:{-1.,1.}) Tray.Bolt(Drain+X*(A*22.)+Y*(15*B)+Z*.22,Z,.66);
    }
    for (int i=-6;i<=6;++i)
        Tray.Box(Drain+X*(3.28*i)+Z*.13,{.73,16.3,.22},Steel,.13);
    Tray.Box(Drain,{21.32,.87,.15},Band);
    Tray.Submit(Body,MetalMat);
}

void BuildReclaimWorks(UProceduralMeshComponent* Works,UProceduralMeshComponent* Cargo,
    UProceduralMeshComponent* Impeller,UMaterialInterface* Metal)
{
    using namespace DreamCisternProps;
    FBuilder B;
    const FColorM Blue(.025f,.38f,.57f,.48f),Orange(.96f,.26f,.03f,.34f);
    auto Pipe=[&](FVector A,FVector D,double R,FColorM C)
    {
        const FVector T=(D-A).GetSafeNormal();
        const double L=(D-A).Size();
        B.Turn({{0,-.5,Steel},{R,-.5,C},{R,L,C},{0,L,Steel}},20,A,T);
        for(double s : {.12,.88})
        {
            const auto Pt=A+T*(s*L);
            B.Turn({{R,-2,Steel},{R+1.65,-2,Steel},{R+1.65,1,Rim},{R,1,Iron}},20,Pt,T);
        }
    };
    auto Run=[&](TArray<FVector> Path,FColorM Col)
    {
        for(int j=1;j<Path.Num();++j)
        {
            Pipe(Path[j-1],Path[j],7.4,Col);
            if(j<Path.Num()-1)B.Box(Path[j],FVector(9),Steel,4.4);
        }
    };
    Run({{273,-142,-1},{273,-142,29},{348,-142,29},{348,-142,228},{430,-142,228},{430,-142,188}},Blue);
    Run({{542,-80,64},{568,-80,64},{568,-249,64},{-200,-249,64},{-200,-249,230},{-200,-25,230},{-200,-25,189}},Orange);
    for(int i=0;i<7;i++)
    {
        FVector Base(-200+i*128.,-249,0);
        B.Box(Base+Z*5,{18,16,5},Iron,1.);
        B.Box(Base+Z*32,{6,7,27},Steel,1.2);
        B.Box(Base+Z*55,{10,11,4},Dark,1.1);
        B.Hoop(Base+Z*64,X,8.1,1.35,Steel);
        for(int j=0;j<2;++j) B.Bolt(Base+X*(j?13:-13)+Z*10,Z,1.6);
    }
    B.Box({347,-143,12},{23,29,12},Dark,2);
    Pipe({348,-163,44},{348,-116,44},21,Paint);
    for(int j=0;j<5;++j)B.Hoop({348,-157+7.*j,44},Y,21.5,1.,Steel);
    B.Box({430,-80,-3},{93,101,3},Iron,1.4);
    B.Box({430,19,1},{92,2,1},Ochre);
    for(int i=0;i<9;i++) B.Box({430+(i-4)*19.,15,1},{4,2,1},Ochre);
    B.Submit(Works,Metal);
    FBuilder Wheel;
    Wheel.Hoop({},Y,14,1.4,Ochre);
    for(int i=0;i<6;i++)
    {
        FQuat Q(Y,i*UE_DOUBLE_PI/3.);
        Wheel.Box(Q.RotateVector(X*8),{6,1.8,1.9},Orange,.56,Q);
    }
    Wheel.Bolt(Y*1.6,Y,4.);
    Wheel.Submit(Impeller,Metal);
    FBuilder Box;
    const FColorM Pine(.69f,.326f,.10f,.02f),Rib(.34f,.123f,.034f,.06f);
    for(int i=0;i<5;i++)Box.Box({0,(i-2)*7.2,13},{22,3.54,13},i%2?Pine:FColorM(.58f,.265f,.085f,.02f),.52);
    for(double Side:{-1.,1.})
    {
        Box.Box({Side*18,0,26},{2,18,.8},Iron,.3);
        for(double End:{-1.,1.})
        {
            Box.Box({Side*18,End*18,13},{2,.8,13},Iron,.34);
            Box.Bolt({Side*18,End*15,26.8},Z,1.2);
            Box.Box({Side*22,0,13+End*10},{1.,18,2.5},Rib,.4);
        }
    }
    Box.Box({0,0,26},{19,2,1},Rib,.3,FQuat(Z,.66));
    Box.Submit(Cargo,Metal);
}
