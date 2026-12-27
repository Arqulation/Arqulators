# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
"""core.py MAME-FOLDER OUTPUT: takes out of MAME's cpu/m37710 what runs instructions, without its registers, timers and ports, for fuzz.cpp"""
import re, sys
folder, out = sys.argv[1:]
head = open(folder + "/m37710.h").read()
i = head.index("class m37710_cpu_device"); body = head[i:head.index("\n};", i) + 3]
skip = re.compile(r"\bauto (p|an)\d|devcb_|address_map|address_space_config|virtual|TIMER_CALLBACK|emu_timer|attotime|device_type|disasm")
body = body.replace("virtual void execute_run() override", "void execute_run()")
lines = [l for l in body.split("\n")[2:] if not skip.search(l)]
enums = head[head.index("enum\n{"):i]
enums = re.sub(r"DECLARE_DEVICE_TYPE.*", "", enums)
text = open(folder + "/m37710.cpp").read()
def part(start, end="\n}\n"):
	a = text.index(start); return text[a:text.index(end, a) + len(end)]
cut = [part("const int m37710_cpu_device::m37710_irq_vectors", "};\n")]
a = text.index("const m37710_cpu_device::opcode_func *const m37710_cpu_device::m37710i_opcodes[4]")
cut.append(text[a:text.index("/* ====", a)] if "/* ====" in text[a:text.index("void m37710_cpu_device::m37710i_update_irqs", a)] else text[a:text.index("void m37710_cpu_device::m37710i_update_irqs", a)])
for f in ("void m37710_cpu_device::m37710i_update_irqs", "void m37710_cpu_device::execute_run", "void m37710_cpu_device::m37710_set_irq_line",
		"void m37710_cpu_device::m37710i_set_execution_mode", "void m37710_cpu_device::m37710i_interrupt_software"):
	cut.append(part(f))
cut = [re.sub(r"standard_irq_callback\([^;]*;", ";", c) for c in cut]
cut[-5] = cut[-5].replace("m37710_intnames[curirq]", '""')
open(out + "/m37710.h", "w").write("#pragma once\n" + enums + "class m37710_cpu_device {\n" + "\n".join(lines) + "\n")
open(out + "/core.inc", "w").write("#define LOGMASKED(...)\n#define LOG(...)\n" + "\n".join(cut))
