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
	defs.append('static void %s(%s) {%s}\n' % (name, ', '.join(cparams) or 'void', body(text, refs)))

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
