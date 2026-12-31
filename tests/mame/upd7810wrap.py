#!/usr/bin/env python3
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
"""Usage: upd7810wrap.py MAME-ROOT TO

Writes MAME's uPD7810, taken from its own source, as a class that runs without the rest of MAME, for ../upd7810lock.cpp.
upd7810stub.hpp stands in for what it uses of MAME.
"""
import re
import sys

sys.stdout = open(sys.argv[2], "w", encoding="utf-8")
d=sys.argv[1]+"/src/devices/cpu/upd7810/"
h=open(d+"upd7810.h").read(); c=open(d+"upd7810.cpp").read(); o=open(d+"upd7810_opcodes.cpp").read(); t=open(d+"upd7810_table.cpp").read(); m=open(d+"upd7810_macros.h").read()
cl=h[h.index("class upd7810_device"):]; cl=cl[:cl.index("\n};")]
flags=cl[cl.index("	// flags"):cl.index("	upd7810_device(const machine_config &mconfig, device_type type")]
body=cl[cl.index("	void update_sio(int cycles);"):]
body=re.sub(r'\s+override|\bvirtual\s+','\t',body.replace(" ATTR_COLD",""))
body=re.sub(r'memory_access<[^;]*>::(cache|specific)','stubmem',body)
body=re.sub(r'devcb_read8::array<8>','stubread_a',body)
print('#include <cstdint>\n#include <cstdio>\n#include <cstdlib>\n#include <cstring>\n#include "upd7810stub.hpp"')
print(re.search(r'#define UPD7810_INTF1.*?#define UPD7810_INTFE1[^\n]*',h,re.S).group(0))
print(m[m.index("#define"):] if "#define" in m else m)
print("class upd7810_device {\npublic:\n"+flags+"\n"+body+"\n\tvoid device_reset(); void execute_run(); void execute_set_input(int,int); void pa_w(uint8_t,uint8_t);\n};")
want=set("RP WP read_pc write_pc write_smh upd7810_take_irq upd7810_to_output_change upd7810_co0_output_change upd7810_co1_output_change upd7810_write_EOM upd7810_write_TXB upd7810_sio_output upd7810_sio_input upd7810_handle_timer0 upd7810_handle_timer1 update_sio handle_timers device_reset execute_run execute_set_input configure_ops".split())
print("#define PAR7(n) ((((n)>>6)^((n)>>5)^((n)>>4)^((n)>>3)^((n)>>2)^((n)>>1)^((n)))&1)\n#define PAR8(n) ((((n)>>7)^((n)>>6)^((n)>>5)^((n)>>4)^((n)>>3)^((n)>>2)^((n)>>1)^((n)))&1)")
for f in re.finditer(r'^[\w ]+upd7810_device::(\w+)\([^)]*\)\n\{.*?^\}',c,re.S|re.M):
    if f.group(1) in want: print(f.group(0)); want.discard(f.group(1))
assert not want,want
i=re.search(r'^void upd7810_device::',o,re.M).start(); print(o[i:])
i=t.index("const struct upd7810_device::opcode_s"); print(t[i:])
