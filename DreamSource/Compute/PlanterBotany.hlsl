// The production graph calls BreedPlant only for the twelve carrier slots. Expensive
// random architecture is generated once at birth; growth only evaluates cached attachment points.
struct DreamInstance { float4 Position; float4 Rotation; float4 Scale; };
struct BranchRecipe { float4 Joint; float4 Elbow; float4 Crown; uint4 Traits; };
cbuffer DreamGlobals { uint4 WorkOrigin; uint4 WorkExtent; };

StructuredBuffer<uint> Newborn;
StructuredBuffer<uint4> Genes;
RWStructuredBuffer<float4> HabitOut;
RWStructuredBuffer<BranchRecipe> ArmOut;
RWStructuredBuffer<float4> PebbleOut;

StructuredBuffer<float4> Beds;
StructuredBuffer<float4> Pebbles;
StructuredBuffer<float4> HabitsIn;
StructuredBuffer<BranchRecipe> Arms;
RWStructuredBuffer<DreamInstance> StoneRows;
RWStructuredBuffer<DreamInstance> StemRows;
RWStructuredBuffer<DreamInstance> LeafRows;
RWStructuredBuffer<DreamInstance> CoralRows;
RWStructuredBuffer<DreamInstance> GoldRows;
RWStructuredBuffer<DreamInstance> LilacRows;

static const float Tau = 6.283185307;
static const uint BranchesPerPot = 6u;
static const uint StonesPerPot = 8u;

uint Hash(uint x)
{
    x ^= x >> 16u; x *= 0x7feb352du;
    x ^= x >> 15u; x *= 0x846ca68bu;
    return x ^ (x >> 16u);
}

float Gene(uint seed, uint trait)
{
    return float(Hash(seed + 0x9e3779b9u * trait) >> 8u) / 16777216.0;
}

float2 Radial(float yaw)
{
    float s, c;
    sincos(yaw, s, c);
    return float2(c, s);
}

[numthreads(16,1,1)]
void BreedPlant(uint3 threadId : SV_DispatchThreadID)
{
    uint pot = threadId.x;
    if (pot >= WorkExtent.x) return;
    if (Newborn[pot] == 0u) return;

    uint4 genome = Genes[pot];
    uint seed = genome.y;
    uint kind = genome.z;
    float bearing = Tau * Gene(seed, 1);
    float reach = lerp(0.82, 1.12, Gene(seed, 2));
    float height = (kind == 0u ? 41.0 : (kind == 1u ? 52.0 : 66.0)) * reach;
    float spread = (kind == 0u ? 28.0 : (kind == 1u ? 22.0 : 17.0)) * reach;
    float3 trunk = float3(Radial(bearing) * lerp(1.0, 8.5, Gene(seed, 3)), height);
    HabitOut[pot] = float4(trunk, lerp(1.05, 1.55, Gene(seed, 4)));

    uint arms = 4u + Hash(seed + 11u) % 3u;
    uint flowers = 2u + Hash(seed + 13u) % (arms - 1u);
    for (uint k = 0; k < BranchesPerPot; ++k) {
        uint branchSeed = Hash(seed + 2341u * (k + 1u));
        // The golden angle spreads the whorls. High branches attach farther up the same stem.
        float tier = float(k) / max(1.0, float(arms - 1u));
        float attach = lerp(0.22, 0.98, tier);
        float yaw = bearing + 2.39996323 * k + (Gene(branchSeed, 1) - 0.5) * 0.36;
        float radius = spread * lerp(1.15, 0.63, tier) * lerp(0.82, 1.16, Gene(branchSeed, 2));
        float lift = height * lerp(0.58, 0.30, tier) * lerp(0.80, 1.20, Gene(branchSeed, 3));
        float3 joint = trunk * attach;
        float3 elbow = joint + float3(Radial(yaw) * (radius * 0.60), lift * 0.34);
        float curvature = (Gene(branchSeed, 4) - 0.5) * 0.63;
        float3 crown = elbow + float3(Radial(yaw + curvature) * (radius * 0.49), lift * 0.78);
        BranchRecipe branch;
        branch.Joint = float4(joint, 0.19 + tier * 0.135 + 0.025 * Gene(branchSeed, 5));
        branch.Elbow = float4(elbow, lerp(0.74, 1.12, Gene(branchSeed, 6)));
        branch.Crown = float4(crown, 0.50 + tier * 0.16 + 0.065 * Gene(branchSeed, 7));
        // Keep the highest crown in bloom. Intermediate side shoots can remain purely vegetative.
        bool flowersHere = k < flowers - 1u || k == arms - 1u;
        branch.Traits = uint4(k < arms, flowersHere, kind, branchSeed);
        ArmOut[pot * BranchesPerPot + k] = branch;
    }

    uint count = 5u + Hash(seed + 19u) % 4u;
    for (uint j = 0; j < StonesPerPot; ++j) {
        uint stoneSeed = Hash(seed + 1613u * (j + 1u));
        float angle = bearing + Tau * j / count + (Gene(stoneSeed, 1) - 0.5) * 0.12;
        // Alternating lanes reserve space for the stem and keep gravel within the 23.7 cm soil rim.
        float radius = ((j & 1u) == 0u ? 16.3 : 9.8) + Gene(stoneSeed, 2) * 0.85;
        float scale = j < count ? lerp(0.60, 0.99, Gene(stoneSeed, 3)) : 0.0;
        PebbleOut[pot * StonesPerPot + j] = float4(Radial(angle) * radius, scale, Tau * Gene(stoneSeed, 4));
    }
}

DreamInstance Instance(float3 origin, float4 orientation, float3 scale)
{
    DreamInstance row;
    row.Position = float4(origin, 1);
    row.Rotation = orientation;
    row.Scale = float4(scale, 0);
    return row;
}

[numthreads(64,1,1)]
void PlaceStones(uint3 threadId : SV_DispatchThreadID)
{
    uint index = threadId.x;
    if (index >= WorkExtent.x) return;
    float4 bed = Beds[index / StonesPerPot];
    float4 stone = Pebbles[index];
    float release = 0.008 + float(index % StonesPerPot) * 0.011;
    float fall = saturate((bed.w - release) / 0.040);
    DreamInstance row = (DreamInstance)0;
    if (stone.z > 0.0 && fall > 0.0) {
        float size = stone.z * smoothstep(0.0, 0.27, fall);
        float elevation = 2.0 * stone.z + 11.0 * (1.0 - fall * fall);
        float4 spin = float4(0, 0, sin(0.5 * stone.w), cos(0.5 * stone.w));
        row = Instance(bed.xyz + float3(stone.xy, elevation), spin, size * float3(1.0, 0.88, 0.82));
    }
    StoneRows[index] = row;
}

// Shortest rotation from a unit mesh axis onto a growth direction, with a stable antiparallel case.
float4 FromTo(float3 axis, float3 direction, float3 perpendicular)
{
    float cosine = dot(axis, direction);
    return cosine < -0.99999 ? float4(perpendicular, 0) : normalize(float4(cross(axis, direction), 1.0 + cosine));
}

DreamInstance Segment(float3 a, float3 b, float radius)
{
    float3 delta = b - a;
    float len = length(delta);
    if (len < 0.03 || radius < 0.01) return (DreamInstance)0;
    float4 rot = FromTo(float3(0,0,1), delta / len, float3(1,0,0));
    // Stem mesh runs from its local origin to (0,0,100), with a base radius of one cm.
    return Instance(a, rot, float3(radius, radius, len * 0.01));
}

[numthreads(64,1,1)]
void GrowBranch(uint3 threadId : SV_DispatchThreadID)
{
    uint index = threadId.x;
    if (index >= WorkExtent.x) return;
    uint pot = index / BranchesPerPot;
    uint k = index % BranchesPerPot;
    float4 bed = Beds[pot];
    float4 habit = HabitsIn[pot];
    BranchRecipe branch = Arms[index];
    float age = bed.w;
    float trunkGrowth = smoothstep(0.145, 0.64, age);
    uint stemBase = pot * (1u + 2u * BranchesPerPot);
    if (k == 0u)
        StemRows[stemBase] = Segment(bed.xyz, bed.xyz + habit.xyz * trunkGrowth, habit.w * sqrt(trunkGrowth));

    bool alive = branch.Traits.x != 0u;
    float sprout = branch.Joint.w;
    float g1 = alive ? smoothstep(sprout, sprout + 0.23, age) : 0.0;
    float g2 = alive ? smoothstep(sprout + 0.08, sprout + 0.37, age) : 0.0;
    // Relative offsets make a growing daughter follow the moving tip of its live parent.
    float3 base = bed.xyz + branch.Joint.xyz * trunkGrowth;
    float3 elbow = base + (branch.Elbow.xyz - branch.Joint.xyz) * g1;
    float3 crown = elbow + (branch.Crown.xyz - branch.Elbow.xyz) * g2;
    StemRows[stemBase + 1u + 2u * k] = Segment(base, elbow, habit.w * 0.71 * sqrt(g1));
    StemRows[stemBase + 2u + 2u * k] = Segment(elbow, crown, habit.w * 0.56 * sqrt(g2));

    float2 outwards = normalize(branch.Crown.xy - branch.Joint.xy);
    float2 sideways = float2(-outwards.y, outwards.x);
    // The birth hash packs four 7-bit leaf angle genes and a 4-bit flower size gene.
    uint leafAndFlowerGenes = branch.Traits.w;
    for (uint leaf = 0u; leaf < 4u; ++leaf) {
        bool upper = leaf >= 2u;
        float signY = (leaf & 1u) != 0u ? 1.0 : -1.0;
        float emergence = sprout + (upper ? 0.20 : 0.085) + float(leaf & 1u) * 0.025;
        float growth = smoothstep(emergence, emergence + 0.15, age);
        DreamInstance row = (DreamInstance)0;
        if (alive && growth > 0.005) {
            float along = (upper ? 0.40 : 0.61) + signY * 0.10;
            float3 origin = upper ? lerp(elbow, crown, along) : lerp(base, elbow, along);
            float leafAngle = float((leafAndFlowerGenes >> (7u * leaf)) & 127u) / 127.0;
            float pitch = 0.16 + 0.49 * leafAngle + 0.38 * (1.0 - growth);
            float3 dir = normalize(float3(outwards * (upper ? 0.58 : 0.36) + signY * sideways * 0.87, pitch));
            // Compose a yaw and pitch, keeping the top of the leaf facing upward on both sides.
            float yaw = 0.5 * atan2(dir.y, dir.x);
            float tilt = -0.5 * asin(dir.z);
            float sy, cy, sp, cp;
            sincos(yaw, sy, cy); sincos(tilt, sp, cp);
            float4 rot = float4(-sy * sp, cy * sp, sy * cp, cy * cp);
            float size = growth * branch.Elbow.w * (upper ? 0.82 : 1.10);
            float width = branch.Traits.z == 2u ? 0.61 : (branch.Traits.z == 0u ? 1.18 : 0.91);
            row = Instance(origin, rot, size * float3(1.0, width, 1.0));
        }
        LeafRows[index * 4u + leaf] = row;
    }

    DreamInstance flower = (DreamInstance)0;
    float bloom = smoothstep(branch.Crown.w, branch.Crown.w + 0.16, age);
    if (alive && branch.Traits.y != 0u && bloom > 0.005) {
        float3 normal = normalize(float3(outwards * 0.55, 1));
        float size = lerp(0.80, 1.23, float(leafAndFlowerGenes >> 28u) / 15.0);
        // Buds lengthen first and open radially after that.
        float petals = size * bloom * (0.25 + 0.75 * bloom);
        flower = Instance(crown, FromTo(float3(0,0,1), normal, float3(1,0,0)),
                          float3(petals, petals, size * sqrt(bloom)));
    }
    float visible = flower.Position.w;
    flower.Position.w = branch.Traits.z == 0u ? visible : 0;
    CoralRows[index] = flower;
    flower.Position.w = branch.Traits.z == 1u ? visible : 0;
    GoldRows[index] = flower;
    flower.Position.w = branch.Traits.z == 2u ? visible : 0;
    LilacRows[index] = flower;
}
