#include "DreamCisternWater.h"
#include "ProceduralMeshComponent.h"
#include "Materials/MaterialInterface.h"

namespace DreamCistern
{
void FDynamicWaterMesh::Quad(int32 A,int32 B,int32 C,int32 D)
{
    Indices.Append({A,C,B,A,D,C});
}

void FDynamicWaterMesh::Apply(UProceduralMeshComponent* Mesh,int32 Section)
{
    Mesh->CreateMeshSection(Section,Vertices,Indices,Normals,UV,{}, {},false);
}

void BuildTankLiquid(UProceduralMeshComponent* Mesh,UMaterialInterface* Body,UMaterialInterface* Top)
{
    FDynamicWaterMesh Side,Cap;
    const FVector Corners[]={{-64.6,-77.6,0},{64.6,-77.6,0},{64.6,77.6,0},{-64.6,77.6,0}};
    for(int i=0;i<4;++i)
    {
        const FVector A=Corners[i],B=Corners[(i+1)%4], Z=FVector::UpVector;
        Side.Vertices.Append({A,B,B+Z,A+Z});
        Side.Normals.AddUninitialized(4);
        for(int k=0;k<4;++k)Side.Normals[4*i+k]=(B-A).Cross(Z).GetSafeNormal();
        Side.UV.Append({FVector2D(0,0),FVector2D(1,0),FVector2D(1,1),FVector2D(0,1)});
        Side.Quad(4*i,4*i+1,4*i+2,4*i+3);
        Cap.Vertices.Add(A+Z);
        Cap.UV.Add(FVector2D(A.X/129.2+.5,A.Y/155.2+.5));
        Cap.Normals.Add(Z);
    }
    Cap.Quad(0,1,2,3);
    Side.Apply(Mesh);
    Cap.Apply(Mesh,1);
    Mesh->SetMaterial(0,Body);
    Mesh->SetMaterial(1,Top);
}

void BuildCisternDisc(UProceduralMeshComponent* Mesh,UMaterialInterface* Mat)
{
    FDynamicWaterMesh Disc;
    Disc.Vertices.Add(FVector::ZeroVector);
    Disc.Normals.Add(FVector::UpVector);
    Disc.UV.Add(FVector2D(.5,.5));
    for(int i=0;i<64;++i)
    {
        const double A=i*UE_DOUBLE_TWO_PI/64.;
        Disc.Vertices.Add(FVector(FMath::Cos(A),FMath::Sin(A),0));
        Disc.Normals.Add(FVector::UpVector);
        Disc.UV.Add(FVector2D(.5+.5*FMath::Cos(A),.5+.5*FMath::Sin(A)));
        Disc.Indices.Append({0,1+(i+1)%64,1+i});
    }
    Disc.Apply(Mesh);
    Mesh->SetMaterial(0,Mat);
}

void BuildFloorSheet(UProceduralMeshComponent* Mesh,UMaterialInterface* Mat)
{
    FDynamicWaterMesh Sheet;
    constexpr int32 W=257,H=161;
    for (int32 Y=0;Y<H;++Y)
    for (int32 X=0;X<W;++X)
    {
        const double U=X/256.,V=Y/160.;
        const int32 I=Sheet.Vertices.Add(FVector((U-.5)*640,(V-.5)*400,.11));
        Sheet.Normals.Add(FVector::UpVector);
        Sheet.UV.Add(FVector2D(U,V));
        if(X && Y) Sheet.Quad(I-W-1,I-W,I,I-1);
    }
    Sheet.Apply(Mesh);
    Mesh->SetBoundsScale(2.f);
    Mesh->SetMaterial(0,Mat);
}

constexpr int32 MaxDrops=176;
static int32 Rings(int32 Lane) {return Lane==0 ? 24 : Lane<MaxTanks ? 10 : 13;}
static int32 Sides(int32 Lane) {return Lane==0 ? 16 : Lane<MaxTanks ? 7 : 9;}

void FWaterEffects::Setup(UProceduralMeshComponent* Mesh,UMaterialInterface* Jet,UMaterialInterface* Drop,int32 N)
{
    NumTanks=N;
    Spray.Reserve(MaxDrops);
    for(int i=0;i<Lanes;++i)
    {
        if (i>=N && i<MaxTanks) continue;
        const int nr=Rings(i),ns=Sides(i);
        for(int a=0;a<nr;++a) for(int b=0;b<=ns;++b)
        {
            const int j=Tubes.Vertices.Add(FVector::ZeroVector);
            Tubes.Normals.Add(FVector::UpVector);
            Tubes.UV.Add(FVector2D(double(b)/ns,double(a)/(nr-1)));
            if (a && b) Tubes.Quad(j-ns-2,j-1,j,j-ns-1);
        }
    }
    for(int i=0;i<MaxDrops;++i)
    {
        const int j=Drops.Vertices.Num();
        for(int k=0;k<6;++k)
        {
            Drops.Vertices.Add(FVector::ZeroVector);
            Drops.Normals.Add(FVector::UpVector);
            Drops.UV.Add(FVector2D((k&1),.5));
        }
        for(int k=0;k<4;++k)
            Drops.Indices.Append({j+4,j+(k+1)%4,j+k,j+5,j+k,j+(k+1)%4});
    }
    Tubes.Apply(Mesh);
    Drops.Apply(Mesh,1);
    Mesh->SetMaterial(0,Jet);
    Mesh->SetMaterial(1,Drop);
    Mesh->SetVisibility(false);
}

void FWaterEffects::Advance(const FModel& Model)
{
    for(int i=Spray.Num()-1;i>=0;--i)
    {
        FSpritz& D=Spray[i];
        D.Life-=Dt;
        D.P+=D.V*Dt;
        D.V.Z-=Gravity*Dt;
        if(D.Life<=0 || D.P.Z<0) Spray.RemoveAtSwap(i,1,EAllowShrinking::No);
    }
    for(const auto& Hit:Model.Impacts)
    {
        const double Power=FMath::Min(6.,Hit.Liters*Hit.Speed*.008);
        int32 Count=FMath::FloorToInt(Power+Random.FRand());
        while(Count-->0 && Spray.Num()<MaxDrops)
        {
            const double A=Random.FRand()*UE_DOUBLE_TWO_PI;
            const double R=Random.FRandRange(24.f,135.f);
            const double Lift=FMath::Clamp(Hit.Speed*.58,105.,250.);
            const FVector V=FVector(Hit.Horizontal*.12,0)+FVector(R*FMath::Cos(A),R*FMath::Sin(A),
                        Lift*(.48+.66*Random.FRand()));
            Spray.Add({Hit.Point+FVector(0,0,1.),V,.32+.92*Random.FRand(),.14+.26*Random.FRand()});
        }
    }
}

void FWaterEffects::Render(UProceduralMeshComponent* Mesh,const FModel& Model)
{
    if (Model.Flight.IsEmpty() && Spray.IsEmpty())
    {
        if(bHadWater) Mesh->SetVisibility(false);
        bHadWater=false;
        return;
    }
    if(!bHadWater) Mesh->SetVisibility(true);
    bHadWater=true;
    for(auto& Path:Paths) Path.Reset();
    for(const auto& Packet:Model.Flight) Paths[Packet.Lane].Add(&Packet);
    int32 Index=0;
    for(int Lane=0;Lane<Lanes;++Lane)
    {
        if(Lane>=NumTanks && Lane<MaxTanks) continue;
        const auto& Path=Paths[Lane];
        const int Nr=Rings(Lane),Ns=Sides(Lane);
        if(Path.IsEmpty())
        {
            for(int n=0;n<Nr*(Ns+1);++n) Tubes.Vertices[Index++]=FVector::ZeroVector;
            continue;
        }
        const FImpact* End=Model.Impacts.FindByPredicate([Lane](const auto& H){return H.Lane==Lane;});
        for(int a=0;a<Nr;++a)
        {
            // Interpolate actual time-of-flight parcels. A closing valve leaves a free tail.
            const double T=double(a)/(Nr-1);
            const double At=(Path.Num()-1)*(1.-T);
            const int i=FMath::FloorToInt(At);
            const FParcel& A=*Path[i];
            const FParcel& B=*Path[FMath::Min(i+1,Path.Num()-1)];
            FVector Center=FMath::Lerp(A.Point,B.Point,At-i);
            if (End) Center+= (End->Point-Path[0]->Point)*FMath::Pow(T,5.);
            const bool Spill=Lane>=MaxTanks;
            const double Stretch=Spill ? 2.05-.5*T : 1.;
            const FVector Speed=FMath::Lerp(A.Speed,B.Speed,At-i);
            const FVector Direction=Speed.GetSafeNormal();
            const FVector Right=FVector(-Direction.Y,Direction.X,0).GetSafeNormal();
            const FVector Up=Direction.Cross(Right);
            const double Radius=FMath::Lerp(A.Radius,B.Radius,At-i)*
                FMath::Sqrt(FMath::Max(.08,Speed.Size2D()/FMath::Max(1.,Speed.Size())));
            const double Phase=Model.Time*24-T*17+Lane;
            for(int b=0;b<=Ns;++b)
            {
                const double Angle=UE_DOUBLE_TWO_PI*b/Ns;
                const double CS=FMath::Cos(Angle),SN=FMath::Sin(Angle);
                const FVector Offset=Right*(CS*Stretch)+Up*(SN/Stretch);
                const double Turbulence=1+(.027+.07*T)*FMath::Sin(Phase+Angle*3.)+
                    (Spill?.12:.02)*FMath::Cos(Phase*1.7+Angle*6.);
                Tubes.Vertices[Index]=Center+Offset*(Radius*Turbulence);
                Tubes.Normals[Index++]=(Right*(CS/Stretch)+Up*(SN*Stretch)).GetSafeNormal();
            }
        }
    }
    for(int i=0;i<MaxDrops;++i)
    {
        const int j=6*i;
        if (i>=Spray.Num())
        {
            for(int k=0;k<6;++k) Drops.Vertices[j+k]=FVector::ZeroVector;
            continue;
        }
        const auto& S=Spray[i];
        FVector X,Y;
        const FVector D=S.V.GetSafeNormal();
        D.FindBestAxisVectors(X,Y);
        const FVector Axes[]={X,Y,-X,-Y,D,-D};
        for(int k=0;k<6;++k)
        {
            Drops.Vertices[j+k]=S.P+Axes[k]*(k<4?S.Size:S.Size*2.);
            Drops.Normals[j+k]=Axes[k];
        }
    }
    Mesh->UpdateMeshSection(0,Tubes.Vertices,Tubes.Normals,Tubes.UV,{}, {});
    Mesh->UpdateMeshSection(1,Drops.Vertices,Drops.Normals,Drops.UV,{}, {});
}
}
