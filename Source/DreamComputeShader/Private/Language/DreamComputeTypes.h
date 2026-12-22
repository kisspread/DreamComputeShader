#pragma once
#include "DreamPipelineLanguage.h"
#include "Misc/SecureHash.h"

namespace DreamDCS
{
inline int32 BuiltinStride(const FString &Type)
{
    if (Type == TEXT("DreamInstance"))
        return 48;
    for (const TCHAR *Base : {TEXT("float"), TEXT("int"), TEXT("uint")})
    {
        const FString Prefix(Base);
        if (Type == Prefix)
            return 4;
        if (Type.StartsWith(Prefix, ESearchCase::CaseSensitive) && Type.Len() == Prefix.Len() + 1)
        {
            const TCHAR Digit = Type[Prefix.Len()];
            if (Digit >= '2' && Digit <= '4')
                return 4 * (Digit - '0');
        }
    }
    return 0;
}

inline int32 HalfTexelStride(const FString &Type)
{
    if (Type == TEXT("half")) return 2;
    if (Type == TEXT("half2")) return 4;
    if (Type == TEXT("half4")) return 8;
    return 0;
}

inline FString HashString(const FString &Text)
{
    FTCHARToUTF8 Bytes(*Text);
    return FMD5::HashBytes(reinterpret_cast<const uint8 *>(Bytes.Get()), Bytes.Length());
}

inline const TCHAR *KindName(EDreamResourceKind K)
{
    return K == EDreamResourceKind::Buffer           ? TEXT("buffer")
           : K == EDreamResourceKind::Counter        ? TEXT("counter")
           : K == EDreamResourceKind::Texture3D      ? TEXT("texture3d")
           : K == EDreamResourceKind::Texture2DArray ? TEXT("texture2darray")
                                                     : TEXT("texture2d");
}
inline const TCHAR *LifeName(EDreamResourceLife K)
{
    return K == EDreamResourceLife::Input ? TEXT("input") : K == EDreamResourceLife::State ? TEXT("state") : TEXT("temp");
}

}
