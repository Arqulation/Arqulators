#!/usr/bin/env python3
# Copyright (c) 2026 Magnominus
#
# SPDX-License-Identifier: GPL-2.0-or-later
"""mkh8.py MAME-SOURCE : writes src/h8.inc, the H8/300H's instructions, out of the list in MAME's devices/cpu/h8/h8.lst and their sums in h8.cpp (BSD-3-Clause, Olivier Galibert)

An instruction is `H8_OP(name, words before the one that tells it, first word, its mask, telling words…, { … })`; src/h83007.c gives the names in them their meaning."""
import re, sys

path = sys.argv[1] + "/src/devices/cpu/h8/h8.lst"
sums = open(sys.argv[1] + "/src/devices/cpu/h8/h8.cpp", encoding="utf-8").read()
macros, ops, states, into = {}, [], {}, None
for line in open(path, encoding="utf-8"):
	line = line.rstrip()
	if not line or line.startswith("#"):
		continue
	if line[0] in " \t":
		words = line.split()
		if into is None:
			continue
		if words[0] in macros:
			names, body = macros[words[0]]
			values = words[1:len(names)] + [" ".join(words[len(names):])] if names else []
			for text in body:
				for name, value in zip(names, values):
					text = text.replace(name, value)
				into.append(text)
		else:
			into.append(line)
		continue
	words = line.split()
	if words[0] == "macro":
		into = []
		macros[words[1]] = (words[2:], into)
	elif len(words) <= 3:
		into = [] if len(words) == 2 or words[2] == "h" else None
		if into is not None:
			states[words[1]] = into
	elif len(words) < 7 or words[6] == "h":
		into = []
		ops.append((words, into))
	else:
		into = None


def more(words):
	"""how many words follow the ones that tell the instruction"""
	a, b, skip = words[4], words[5], int(words[2])
	n = 0
	if not skip:
		n += (a in ("abs16", "abs16e", "abs22e", "abs24e") or b == "abs16") + 2 * ("abs32" in (a, b))
	n += a in ("imm16", "rel16") or "r16d16h" in (a, b) or "r32d16h" in (a, b)
	return n + 2 * (a == "imm32" or "r32d32hh" in (a, b))


def c(text):
	text = re.sub(r"\b(s8|s16|s32|u8|u16|u32|u64)\(", lambda m: "(%s) (" % {"s": "int%s_t", "u": "uint%s_t"}[m[1][0]].__mod__(m[1][1:]), text)
	text = re.sub(r"\b(s8|s16|s32|u8|u16|u32|u64) (?=\w)", lambda m: {"s": "int%s_t ", "u": "uint%s_t "}[m[1][0]] % m[1][1:], text)
	text = re.sub(r"\b(do_\w+|read\w+|write\w+|r\d+_[rw]|set_n\w+|internal|prefetch\w*|update_irq_filter|irq_setup|interrupt_taken|trapa_setup|suspend\w*)\(", r"\1(c, ", text)
	text = text.replace("(c, )", "(c)")
	text = re.sub(r"\bm_(\w+)", r"c->\1", text)
	return text.replace("c->mode_advanced", "true").replace("c->has_hc", "true").replace("c->has_mac", "false").replace("0x100000000ULL", "0x100000000")


def body(lines, first, extra):
	out = []
	for k in range(extra):
		out += ["\tm_IR[%d] = read16i(m_PC);" % (first + k), "\tm_PC += 2;"]
	return "\n".join(c(x) for x in out + [x for x in lines if "debugger_" not in x and "logerror" not in x])


out = ["/* Copyright (c) Olivier Galibert", " * Copyright (c) 2026 Magnominus", " *", " * SPDX-License-Identifier: BSD-3-Clause", " *",
	" * Written by tools/mkh8.py out of MAME's devices/cpu/h8/h8.cpp and the h8.lst beside it (BSD-3-Clause). */", "", "#ifndef ARQCADE_H8_SUMS", "#define ARQCADE_H8_SUMS"]
for kind, name, takes, text in re.findall(r"^(u8|u16|u32|void) h8_device::(do_\w+|set_n\w+)\(([^)]*)\)\n\{\n(.*?)^\}", sums, re.M | re.S):
	if not re.search(r"2_\d+$", name):
		out.append("static %s%s(struct H83007* c, %s) {\n%s}" % (c(kind + " x")[:-1], name, c(takes), c(re.sub(r"\bc\b", "carry", text))))
out += ["#endif", ""]
for words, lines in ops:
	v, m, skip = words[0], words[1], int(words[2])
	v += "0" * (12 - len(v))
	m += "0" * (12 - len(m))
	n = len(words[0]) // 4
	name = re.sub(r"\W", "_", "_".join(words[3:4] + [x for x in words[4:6] if x != "-"])) + "_" + words[0]
	if name.startswith("sleep"):
		lines = lines[:3] + ["\tm_asleep = true;"]
	out.append("H8_OP(%s, %d, %d, 0x%s, 0x%s, 0x%s, 0x%s, 0x%s, 0x%s, {\n%s\n})" % (name, n, skip, v[:4], m[:4], v[4:8], m[4:8], v[8:], m[8:], body(lines, n + skip, more(words))))
for name in ("reset", "irq"):
	out.append("H8_STATE(%s, {\n%s\n})" % (name, body(states[name], 0, 0)))
open("src/h8.inc", "w", encoding="utf-8").write("\n".join(out) + "\n")
print(len(ops), "instructions")
