#!/usr/bin/env bash
# cc.sh <source.cpp> <object-name>: compile one original Altona/werkkzeug4 source for the oracle (env: W = work dir).
# -fshort-wchar: the sources use a 2-byte sChar. -fno-delete-null-pointer-checks: the original calls members through null
# pointers and tests `if(this)` (Wz4BaseNode::AddRef); GCC at -O1 would delete the test. Sources are Latin-1.
exec g++ -std=gnu++98 -O1 -g -w -fpermissive -fno-strict-aliasing -fno-delete-null-pointer-checks -fno-rtti -fshort-wchar \
  -finput-charset=latin1 -msse -D__stdcall= '-D__assume(x)=(void)0' \
  '-DsCONFIG_GUID={0xB405548B,{0xF306,0x45C9,0x856B},{0x76,0x7B,0xB3,0xF6,0xB6,0xE0}}' \
  -DsCONFIG_BUILD_DEBUG -DsCONFIG_RENDER_BLANK -DsCONFIG_OPTION_SHELL -DsCONFIG_SYSTEM_LINUX \
  -I"$W/altona/main" -I"$W/wz4" -I"$W" -I"$W/altona" -c "$1" -o "$W/obj/$2.o"
