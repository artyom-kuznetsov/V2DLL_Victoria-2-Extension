#include "lobby_checksum_safe.h"
#include <stdio.h>
#define CHECK(x) do {if(!(x)){printf("FAIL line %d\n",__LINE__);return 1;}}while(0)
int main(){
    char out[5]{};
    lobby_checksum::Encode(0,out);CHECK(strcmp(out,"AAAA")==0);
    lobby_checksum::Encode(0x1234,out);CHECK(strcmp(out,"GFSB")==0);
    lobby_checksum::Encode(0xFFFFFFFFu,out);CHECK(strcmp(out,"BBBB")==0);
    CHECK(!lobby_checksum::Read(nullptr,out)&&strcmp(out,"????")==0);
    CHECK(!lobby_checksum::Read(reinterpret_cast<void*>(1),out));
    lobby_checksum::String32 s{};s.capacity=15;s.size=4;memcpy(s.bytes,"ABCD",5);
    CHECK(lobby_checksum::Read(&s,out)&&strcmp(out,"ABCD")==0);
    s.size=3;CHECK(!lobby_checksum::Read(&s,out)&&strcmp(out,"????")==0);
    s.size=4;s.bytes[1]='?';CHECK(!lobby_checksum::Read(&s,out));
    s.bytes[1]='B';s.bytes[4]='X';CHECK(!lobby_checksum::Read(&s,out));
    s.capacity=31;uint32_t bad=1;memcpy(s.bytes,&bad,4);CHECK(!lobby_checksum::Read(&s,out));
    auto* heap=static_cast<char*>(VirtualAlloc(nullptr,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    CHECK(heap);memcpy(heap,"WXYZ",5);uint32_t p=static_cast<uint32_t>(reinterpret_cast<uintptr_t>(heap));memcpy(s.bytes,&p,4);
    CHECK(lobby_checksum::Read(&s,out)&&strcmp(out,"WXYZ")==0);
    VirtualFree(heap,0,MEM_RELEASE);CHECK(!lobby_checksum::Read(&s,out));
    CHECK(!lobby_checksum::ReadGlobal(1,0xDC,out));
    puts("PASS: checksum encoding, native checksum, missing/invalid/freed memory and ???? fallback");
    return 0;
}
