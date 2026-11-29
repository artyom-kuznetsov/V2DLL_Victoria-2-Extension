#pragma once
#include <windows.h>
#include <stdint.h>
#include <string.h>

namespace lobby_checksum {
struct String32 { char bytes[16]; uint32_t size, capacity; };
static_assert(sizeof(String32)==24,"Victoria II string ABI");
inline void Encode(uint32_t sum,char (&out)[5]) {
    const int64_t signedSum=(sum&0x80000000u)
        ? static_cast<int64_t>(sum)-0x100000000LL
        : static_cast<int64_t>(sum);
    static const unsigned shifts[4]={0,4,8,12};
    for(unsigned i=0;i<4;++i) {
        const int64_t divisor=1LL<<shifts[i];
        const int64_t shifted=signedSum>=0
            ? signedSum/divisor
            : -((-signedSum+divisor-1)/divisor);
        int64_t remainder=shifted%26;
        if(remainder<0)remainder=-remainder;
        out[i]=static_cast<char>('A'+remainder);
    }
    out[4]='\0';
}
// Read the cached engine string without calling game code; any live-object
// fallback belongs in a caller that can guard the object's lifetime.
inline bool Read(const void* address, char (&out)[5]) {
    memcpy(out,"????",5);
    if (!address) return false;
    __try {
        String32 value{}; memcpy(&value,address,sizeof(value));
        if(value.size!=4 || value.capacity<value.size) return false;
        const char* text=value.bytes;
        if(value.capacity>=16) {
            uint32_t pointer=0;memcpy(&pointer,value.bytes,sizeof(pointer));
            text=reinterpret_cast<const char*>(static_cast<uintptr_t>(pointer));
        } else if(value.capacity!=15) return false;
        char copy[5]{};memcpy(copy,text,sizeof(copy));
        if(copy[4]!=0) return false;
        for(unsigned i=0;i<4;++i)if(copy[i]<'A'||copy[i]>'Z')return false;
        memcpy(out,copy,5);return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
inline bool ReadGlobal(uintptr_t slot,uintptr_t field,char (&out)[5]) {
    memcpy(out,"????",5);
    if(!slot)return false;
    __try {
        uintptr_t object=0;memcpy(&object,reinterpret_cast<void*>(slot),sizeof(object));
        if(object<0x10000 || object+field<object)return false;
        return Read(reinterpret_cast<void*>(object+field),out);
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
}
