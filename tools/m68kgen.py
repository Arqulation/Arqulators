#!/usr/bin/env python3
# m68kgen.py <ares checkout> <out.inc>: makes cpu/m68k/m68k-ops.inc, the 68000's instructions and its decode
# table, from ares's component/processor/m68000 (instructions.cpp and instruction.cpp), rewritten from
# C++ to C: a template's Size becomes a first argument, overloads get their argument kinds in their
# names (E: effective address, D and A: registers, I: a number), and nall's bit accessors become shifts.
# The files here were made from ares at dd737665221a6f58c6c4d2547d2f38b0abe3aef0, the commit arqGEN's
# tools/ref/build.sh builds its references from.
import re, sys

ares, out = sys.argv[1], sys.argv[2]
m = ares + '/ares/component/processor/m68000/'
KINDS = {'EffectiveAddress': ('E', 'struct M68kEa* '), 'DataRegister': ('D', 'struct M68kDr '), 'AddressRegister': ('A', 'struct M68kAr ')}
HELPERS = ('clip|sign|bits|bytes|msb|lsb|mask|extension|push|pop|fetch|prefetch|prefetched|idle|wait|exception|interrupt|supervisor|condition|'
           'readCCR|readSR|writeCCR|writeSR|ADD|AND|ASL|ASR|CMP|EOR|LSL|LSR|OR|ROL|ROR|ROXL|ROXR|SUB|read|write')
TEMPLATE_ARGS = {'read': 3, 'write': 2, 'ADD': 2, 'SUB': 2}
# What ares's 68000 doesn't have, put at the start of an instruction behind a switch the machine defines.
# M68K_SR_PRIVILEGED: MOVE from SR is privileged, as on the MC68010. Motorola's Programmer's Reference
# Manual lists the MC68EC000 with it; its M68000 User's Manual says the MC68010 only.
# M68K_SCC68070: RTE reads the format word of the SCC68070's frames (m68k.inc's m_rte070).
VARIANTS = {'MOVE_FROM_SR_E': '#ifdef M68K_SR_PRIVILEGED\n  if(!m_supervisor()) return;\n#endif\n',
            'RTE': '#ifdef M68K_SCC68070\n  m_rte070();\n  return;\n#endif\n'}


def params_of(text):
	kinds, cparams, eas = '', [], []
	for p in [p.strip() for p in text.split(',') if p.strip()]:
		kind, name = p.rsplit(' ', 1)
		letter, ctype = KINDS.get(kind, ('I', 'u32 '))
		kinds += letter
		cparams.append(ctype + name)
		if letter == 'E':
			eas.append(name)
	return kinds, cparams, eas


def templates(text):
	def call(match):
		name, args = match[1], [a.strip() for a in match[2].split(',')]
		args += ['0'] * (TEMPLATE_ARGS.get(name, 1) - len(args))
		return '%s(%s%s' % (name, ', '.join(args), ')' if match[3] == ')' else ', ')
	return re.sub(r'\b(\w+)<([\w ,]+)>\((\)?)', call, text)


def body(text, eas):
	text = text.replace('if constexpr(', 'if(')
	text = re.sub(r'(\w+)\.bit\((\w+)\) \^= 1;', r'\1 ^= 1u << (\2);', text)
	text = re.sub(r'(\w+)\.bit\((\w+)\) = 0;', r'\1 &= ~(1u << (\2));', text)
	text = re.sub(r'(\w+)\.bit\((\w+)\) = 1;', r'\1 |= 1u << (\2);', text)
	text = re.sub(r'([\w.]+)\.bit\((\d+),(\d+)\)', lambda b: '((%s) >> %s & %d)' % (b[1], b[2], (1 << (int(b[3]) - int(b[2]) + 1)) - 1), text)
	text = re.sub(r'([\w.]+)\.bit\((\w+)\)', r'((\1) >> (\2) & 1)', text)
	for ea in eas:
		text = re.sub(r'(?<![\w.])' + ea + r'\.', ea + '->', text)
	text = templates(text)
	text = re.sub(r'\bprefetched\((\w+)\)', r'prefetchedEa(\1)', text)
	text = re.sub(r'(?<![\w.])(' + HELPERS + r'|prefetchedEa)\(', r'm_\1(', text)
	text = re.sub(r'(?<![\w.])r\.', 'm68k.r.', text)
	text = re.sub(r'\bn(8|16|32|64)\b', r'u\1', text)
	text = re.sub(r'\b([us](?:8|16|32|64))\(', r'(\1) (', text)
	text = text.replace('Exception::', 'Exception_').replace('Vector::', 'Vector_')
	text = re.sub(r'DataRegister\{([^}]*)\}', r'((struct M68kDr) { (\1) & 7 })', text)
	text = re.sub(r'AddressRegister\{([^}]*)\}', r'((struct M68kAr) { (\1) & 7 })', text)
	text = text.replace('bit::count(', '__builtin_popcount(')
	# MOVEP's byte mask, 0xff shifted by up to 24: in C an int shifted into its sign bit is undefined.
	text = text.replace('~(0xff << shift)', '~(0xffu << shift)')
	text = re.sub(r'm_exception\(([^(),]+), ([^(),]+)\)', r'm_exception(\1, \2, 0)', text)
	text = text.replace('lockable()', 'M68K_LOCKABLE')
	text = re.sub(r'\bAddressRegister (\w+)\{([^}]*)\};', r'struct M68kAr \1 = { (\2) & 7 };', text)
	text = re.sub(r'\bDataRegister (\w+)\{([^}]*)\};', r'struct M68kDr \1 = { (\2) & 7 };', text)
	text = re.sub(r'for\((\w+) (\w+)\s*: range\((.*)\)\) \{', lambda f: 'for(%s %s = 0; %s < (%s); ++%s) {' % ('u32' if f[1] == 'auto' else f[1], f[2], f[2], f[3], f[2]), text)
	text = re.sub(r'for\((\w+) (\w+)\s*: range\(([^)]*)\)\)', lambda f: 'for(%s %s = 0; %s < (%s); ++%s)' % ('u32' if f[1] == 'auto' else f[1], f[2], f[2], f[3], f[2]), text)
	return text


lines = ['// Made by tools/m68kgen.py from ares\'s 68000 (component/processor/m68000); edit that, not this.', '']
source = open(m + 'instructions.cpp').read()
functions, protos, defs, specials = {}, [], [], {}
for f in re.finditer(r'^(template<(?:u32 Size)?> )?auto M68000::instruction(\w+)(<\w+>)?\((.*?)\) -> void \{\n(.*?)^\}', source, re.S | re.M):
	kinds, cparams, eas = params_of(f[4])
	name = f[2] + ('_' + kinds if kinds else '')
	sized = f[1] == 'template<u32 Size> '
	if f[3]:  # a specialization: its own function, reached through one that takes the size
		specials.setdefault((name, tuple(cparams)), []).append(f[3][1:-1])
		cname = 'instruction%s_%s' % (name, f[3][1:-1])
	else:
		cname = 'instruction' + name
		functions[name] = sized
	signature = 'static inline __attribute__((always_inline)) void %s(%s)' % (cname, ', '.join((['u32 Size'] if sized else []) + cparams) or 'void')
	protos.append(signature + ';')
	text = body(f[5], eas)
	# calls of other instructions: by the kinds in the name of the one with that many arguments
	defs.append(signature + ' {\n' + VARIANTS.get(name, '') + text + '}\n')
for (name, cparams), sizes in specials.items():
	functions[name] = True
	args = ', '.join(p.rsplit(' ', 1)[1] for p in cparams)
	signature = 'static inline __attribute__((always_inline)) void instruction%s(%s)' % (name, ', '.join(['u32 Size'] + list(cparams)))
	protos.append(signature + ';')
	defs.append(signature + ' {\n' + ''.join('  if(Size == %s) instruction%s_%s(%s);\n' % (s, name, s, args) for s in sizes) + '}\n')
lines += protos + [''] + defs

# The decode table: ares's constructor, its lambdas as { handler, arguments }.
source = open(m + 'instruction.cpp').read()
table = re.search(r'^M68000::M68000\(\) \{\n(.*?)^  #undef bind', source, re.S | re.M)[1]
table = table[table.index('  //ABCD'):]
handlers, types, init = [], {}, []
for line in table.split('\n'):
	d = re.match(r'(\s*)(EffectiveAddress|DataRegister|AddressRegister) (\w+)\{(.*)\};', line)
	b = re.match(r'(\s*(?:if\([^)]*\) )?)bind\((.*)\);', line)
	if d:
		types[d[3]] = KINDS[d[2]][0]
		init.append('%s%s%s = %s;' % (d[1], KINDS[d[2]][1].replace('* ', ' '), d[3], 'm_ea(%s)' % d[4] if d[2] == 'EffectiveAddress' else '{ (%s) & 7 }' % d[4]))
	elif b:
		parts = [p.strip() for p in b[2].split(',')]
		opcode, name, args = parts[0], parts[1], parts[2:]
		size = re.search(r'<(\w+)>', name)
		name = re.sub(r'<\w+>', '', name) + ('_' + ''.join(types.get(a, 'I') for a in args) if args else '')
		handler = (name, size[1] if size else None, ''.join(types.get(a, 'I') for a in args))
		if handler not in handlers:
			handlers.append(handler)
		packed = ['m_packEa(%s)' % a if types.get(a) == 'E' else a + '.number' if types.get(a) in ('D', 'A') else a for a in args] + ['0', '0']
		init.append('%sm68kBind(%s, %d, %s, %s);' % (b[1], opcode, handlers.index(handler) + 1, packed[0], packed[1]))
	else:
		line = re.sub(r'pattern\("([^"]*)"\)', lambda p: '0x%04x' % int(''.join('1' if c == '1' else '0' for c in p[1].replace(' ', '')), 2), line)
		line = re.sub(r'for\((?:n\d+|u32|auto) (\w+)\s*: range\(([^)]*)\)\)', r'for(u32 \1 = 0; \1 < (\2); ++\1)', line)
		line = re.sub(r'\bunbind\((.*)\);', r'm68kOps[\1].handler = 0;', line)
		line = re.sub(r'\bn\d+\b', 'u32', line.replace('instructionTable[', 'm68kOps[').replace('auto ', 'u32 '))
		line = re.sub(r'm68kOps\[(\w+)\]\)', r'm68kOps[\1].handler)', line)
		init.append(line)
lines.append('static void m68kBuildTable(void) {')
lines += init
lines.append('}\n')
lines.append('static inline __attribute__((always_inline)) void m68kExecute(const struct M68kOp* op) {')
lines.append('\tstruct M68kEa a, b;\n\t(void) a, (void) b;\n\tswitch (op->handler) {')
for n, (name, size, kinds) in enumerate(handlers):
	args, setup = [], ''
	for i, kind in enumerate(kinds):
		field = 'op->' + 'ab'[i]
		if kind == 'E':
			setup += '%s = m_unpackEa(%s); ' % ('ab'[i], field)
			args.append('&' + 'ab'[i])
		elif kind == 'D':
			args.append('(struct M68kDr) { (u8) %s }' % field)
		elif kind == 'A':
			args.append('(struct M68kAr) { (u8) %s }' % field)
		else:
			args.append(field)
	lines.append('\tcase %d: %sinstruction%s(%s); return;' % (n + 1, setup, name, ', '.join(([size or 'Long'] if functions.get(name) else []) + args)))
lines.append('\t}\n}\n')
open(out, 'w').write('\n'.join(lines))
print(len(defs), 'functions,', len(handlers), 'handlers')
