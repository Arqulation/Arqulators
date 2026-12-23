#!/usr/bin/env python3
# z80gen.py <ares checkout> <out.inc>: makes cpu/z80/z80-ops.inc, the Z80's instructions and decode tables,
# from ares's component/processor/z80 (instructions.cpp and instruction.cpp), rewritten from C++ to C:
# references become pointers, nall's bit accessors become BIT/BITS, and each register passed to an
# instruction is passed by address. The flags are separate bytes here (z80.inc), so the three
# instructions that take AF whole pack and unpack them around the call.
# The files here were made from ares at dd737665221a6f58c6c4d2547d2f38b0abe3aef0, the commit arqGEN's
# tools/ref/build.sh builds its references from.
import re, sys

ares, out = sys.argv[1], sys.argv[2]
z = ares + '/ares/component/processor/z80/'
ALU = 'ADD|AND|BIT|CP|DEC|IN|INC|OR|RES|RLC|RL|RRC|RR|SET|SLA|SLL|SRA|SRL|SUB|XOR'
BUS = 'read|write|in|out|operand|operands|push|pop|wait|opcode|parity'
TYPES = {'n16&': 'u16*', 'n8&': 'u8*', 'n3': 'unsigned', 'n2': 'unsigned', 'bool': 'bool', 'n8': 'u8', 'n16': 'u16'}


def args_of(text, at):
	"""The arguments of the call whose '(' is at text[at], and the index after its ')'."""
	depth, start, args = 0, at + 1, []
	for i in range(at, len(text)):
		c = text[i]
		if c == '(':
			depth += 1
		elif c == ')':
			depth -= 1
			if depth == 0:
				args.append(text[start:i].strip())
				return args, i + 1
		elif c == ',' and depth == 1:
			args.append(text[start:i].strip())
			start = i + 1
	raise ValueError(text[at:at + 40])


def default_arg(text, name, count, value):
	"""Calls of name with one argument fewer than count get value as the last."""
	result, i = '', 0
	for m in re.finditer(r'\b' + name + r'\(', text):
		if m.start() < i:
			continue
		args, end = args_of(text, m.end() - 1)
		result += text[i:m.start()] + name + '(' + ', '.join(args + ([value] if len(args) == count - 1 else [])) + ')'
		i = end
	return result + text[i:]


def bits(text):
	"""x.bit(n), x.bit(lo,hi) and T(expr).bit(n) as BIT and BITS."""
	while True:
		m = re.search(r'\.bit\(', text)
		if not m:
			return text
		args, end = args_of(text, m.end() - 1)
		if text[m.start() - 1] == ')':
			depth, i = 0, m.start() - 1
			while True:
				depth += text[i] == ')'
				depth -= text[i] == '('
				if depth == 0:
					break
				i -= 1
			start = re.search(r'[\w\*]*$', text[:i]).start()
		else:
			start = re.search(r'[\w]+$', text[:m.start()]).start()
		subject = text[start:m.start()]
		text = text[:start] + ('_bit_' if len(args) == 1 else '_bits_') + '(' + subject + ', ' + ', '.join(args) + ')' + text[end:]


def body(text, refs):
	text = bits(text)
	for r in refs:
		text = re.sub(r'(?<![\w.])' + r + r'\b', '(*' + r + ')', text)
	text = default_arg(text, 'ADD', 3, '0')
	text = default_arg(text, 'SUB', 3, '0')
	text = default_arg(text, 'displace', 2, '5')
	text = re.sub(r'\b(' + ALU + r')\(', r'alu\1(', text)
	text = text.replace('_bit_(', 'BIT(').replace('_bits_(', 'BITS(')
	text = re.sub(r'(?<![\w.])(' + BUS + r')\(', r'z\1(', text)
	text = re.sub(r'\bn8\(', '(u8) (', text)
	text = re.sub(r'\bn9\(', '(u16) (', text)
	text = re.sub(r'\bn8 ', 'u8 ', text)
	text = text.replace('MOSFET::', 'MOSFET_').replace('&ix.word', '&z80.ix.word').replace('&iy.word', '&z80.iy.word')
	# x.byte(n) = value
	text = re.sub(r'(\(\*\w+\))\.byte\((\d)\) = (.*);',
	              lambda m: '%s = (u16) ((%s & ~(0xff << %d)) | %s << %d);' % (m[1], m[1], 8 * int(m[2]), m[3], 8 * int(m[2])), text)
	return text


# The address on the bus during each instruction's internal cycles, in the order it waits, for a machine whose
# memory delays the CPU by it (Z80_INTERNAL in z80.inc): the last one the bus had, which is IR's (the refresh)
# after an opcode fetch and the operand's, (PC - 1), or the data's after a read or a write. By the 48K
# Spectrum's documented delays (worldofspectrum.org/faq/reference/48kreference.htm), which leave out IR's.
IR, OPERAND = 'z80.ir.word', 'PC - 1'
WAITS = {
	'ADC_hl_rr': [IR, IR], 'ADD_hl_rr': [IR, IR], 'SBC_hl_rr': [IR, IR],
	'BIT_o_irr_r': ['(*addr)'], 'CALL_c_nn': [OPERAND],
	'CPD': ['_HL + 1'], 'CPDR': ['_HL + 1'], 'CPI': ['_HL - 1'], 'CPIR': ['_HL - 1'],
	'DEC_irr': ['addr'], 'INC_irr': ['addr'], 'DEC_rr': [IR], 'INC_rr': [IR],
	'DJNZ_e': [IR, OPERAND], 'JR_c_e': [OPERAND], 'EX_irr_rr': ['(*x) + 1', '(*x)'],
	'IND': [IR], 'INI': [IR], 'OUTD': [IR], 'OUTI': [IR],
	'INDR': ['_HL + 1'], 'INIR': ['_HL - 1'], 'OTDR': ['BC'], 'OTIR': ['BC'],
	'LD_irr_n': [OPERAND], 'LD_r_r1': [IR], 'LD_r_r2': [IR], 'LD_sp_rr': [IR],
	'LDD': ['DE + 1'], 'LDDR': ['DE + 1'], 'LDI': ['DE - 1'], 'LDIR': ['DE - 1'],
	'PUSH_rr': [IR], 'RET_c': [IR], 'RST_o': [IR], 'RLD': ['HL'], 'RRD': ['HL'],
}
for op in 'RES_o RL RLC RR RRC SET_o SLA SLL SRA SRL'.split():
	WAITS[op + '_irr_r'] = ['(*addr)']


# The R800's cycles at the same places (Z80_R800 in z80.inc), 0 where it has none; and what it needs that a Z80
# doesn't: its own waits, a jump's new page, no new page as ex (sp),hl turns to writing, a call's late cycle.
# By the measurements r800.h names.
R800 = {
	'DEC_irr': [1], 'INC_irr': [1], 'RLD': [1], 'RRD': [1], 'PUSH_rr': [1], 'RST_o': [1], 'DJNZ_e': [0, 1], 'JR_c_e': [1],
	'CPD': [1], 'CPI': [1], 'CPDR': [2], 'CPIR': [2],
}
for op in 'RES_o RL RLC RR RRC SET_o SLA SLL SRA SRL'.split():
	R800[op + '_irr_r'] = [1]
OWN = {
	'DI': [('^', 'r800Wait(1);')], 'IM_o': [('^', 'r800Wait(1);')], 'HALT': [('^', 'r800Wait(1);')],
	'RETI': [('^', 'r800Wait(1);')], 'RETN': [('^', 'r800Wait(1);')],
	'IN_a_in': [('A = zin', 'r800Wait(1);')], 'IN_r_ic': [('^', 'r800Wait(1);')],
	'OUT_ic_r': [('^', 'r800Wait(1);')], 'OUT_ic': [('^', 'r800Wait(1);')], 'OUT_in_a': [('zout', 'r800Wait(1);')],
	'JP_rr': [('$', 'r800Jump();')], 'EX_irr_rr': [('zwrite', 'r800Turn((*x));')],
	'JR_c_e': [('zwaitAt(5', 'r800Branch();')], 'DJNZ_e': [('zwaitAt(5', 'r800Branch();')],
	'CALL_c_nn': [('$', 'r800Called();')], 'RST_o': [('$', 'r800Called();')],
}


def own(name, text):
	for before, what in OWN.pop(name.replace('instruction', '', 1), []):
		at = text.index('\n') + 1 if before == '^' else len(text) if before == '$' else text.rindex('\n', 0, text.index(before)) + 1
		text = text[:at] + '  ' + what + '\n' + text[at:]
	return text


def waits(name, text):
	"""zwait(clocks) as zwaitAt(clocks, address, R800's); every wait has its address in WAITS."""
	name = name.replace('instruction', '', 1)
	addresses = WAITS.pop(name, [])
	cycles = R800.pop(name, [0] * len(addresses))
	assert len(cycles) == len(addresses), name
	assert len(re.findall(r'\bzwait\(', text)) == len(addresses), name
	text = re.sub(r'\bzwait\((\w+)\)', lambda m: 'zwaitAt(%s, %s, %d)' % (m[1], addresses.pop(0), cycles.pop(0)), text)
	if name == 'JP_c_nn':
		text = text.replace('if(c) PC = WZ;', 'if(!c) return;\n  r800Jump();\n  PC = WZ;')
		assert 'r800Jump' in text
	return own(name, text)


lines = ['// Made by tools/z80gen.py from ares\'s Z80 (component/processor/z80); edit that, not this.', '']
protos, defs = [], []
source = open(z + 'instructions.cpp').read()
for m in re.finditer(r'^auto Z80::(\w+)\((.*?)\) -> void \{(.*?)^\}', source, re.S | re.M):
	name, params, text = m[1], m[2], m[3]
	refs, cparams = [], []
	for p in [p.strip() for p in params.split(',') if p.strip()]:
		kind, pname = p.rsplit(' ', 1) if ' ' in p else (p, '')
		if kind.endswith('&'):
			refs.append(pname)
		cparams.append(TYPES[kind] + ' ' + pname)
	protos.append('static void %s(%s);' % (name, ', '.join(cparams) or 'void'))
	defs.append('static void %s(%s) {%s}\n' % (name, ', '.join(cparams) or 'void', waits(name, body(text, refs))))

assert not WAITS and not R800 and not OWN, (WAITS, R800, OWN)
lines += protos + [''] + defs
REGS = set('A B C D E H L _H _L I R _ AF BC DE HL _HL SP IX IY AF_ BC_ DE_ HL_ addr'.split())
source = open(z + 'instruction.cpp').read()
for table, signature in (('instruction', 'u8 code'), ('instructionCB', 'u8 code'), ('instructionCBd', 'u16 addr, u8 code'), ('instructionED', 'u8 code')):
	m = re.search(r'^auto Z80::' + table + r'\(n\d+ \w+(?:, n8 code)?\) -> void \{(.*?)^\}', source, re.S | re.M)
	lines.append('static void %sCode(%s) {' % (table, signature))
	lines.append('\tu8 _;\n\t(void) _;\n\tswitch (code) {')
	for op in re.finditer(r'^  op\((0x[0-9a-f]{2}), (\w+)(?:, (.*))?\)$', m[1], re.M):
		args = [a.strip() for a in (op[3] or '').split(',') if a.strip()]
		call = 'instruction%s(%s)' % (op[2], ', '.join('&' + a if a in REGS else a for a in args))
		if 'AF' in args or 'AF_' in args:
			call = 'z80PackFlags(); ' + call + '; z80UnpackFlags()'
		lines.append('\tcase %s: %s; return;' % (op[1], call))
	lines.append('\t}')
	if table != 'instruction':
		lines.append('\t// Undefined instructions are NOP.\n\tinstructionNOP();')
	lines.append('}\n')
open(out, 'w').write('\n'.join(lines))
