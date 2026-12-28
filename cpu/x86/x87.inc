/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// The arithmetic of Intel's 80387 and of the floating-point unit in the 80486, on x86.fpu: x86e.inc includes this and has the
// instructions' decoding and memory. It is all in integers, so it gives the same bits on every machine.
//
// Written from Intel's 486 Programmer's Reference Manual (chapters 14 to 19) and compared with what a present x87 gives, which the basic
// operations match to the bit and flag. The transcendental ones are rounded from about 100 bits; a chip's own are a last place away here and there.
// The trigonometric ones reduce by the 66 bits of pi that the chips have.

// 128 bits, as two halves: 32-bit machines have no such integer
typedef struct { uint64_t high, low; } X87Wide_;
static X87Wide_ const x87One_ = { (uint64_t) 1 << 63, 0 };   // as a fraction of 127 bits

static inline X87Wide_ x87Wide_(uint64_t high, uint64_t low) { return (X87Wide_) { high, low }; }
static inline bool x87Any_(X87Wide_ a) { return a.high | a.low; }
static inline bool x87Less_(X87Wide_ a, X87Wide_ b) { return a.high < b.high || (a.high == b.high && a.low < b.low); }
static inline X87Wide_ x87Plus_(X87Wide_ a, X87Wide_ b) {
	uint64_t const low = a.low + b.low;
	return (X87Wide_) { a.high + b.high + (low < a.low), low };
}
static inline X87Wide_ x87Minus_(X87Wide_ a, X87Wide_ b) { return (X87Wide_) { a.high - b.high - (a.low < b.low), a.low - b.low }; }
// (By up to 127)
static inline X87Wide_ x87Left_(X87Wide_ a, unsigned n) {
	return n > 63 ? (X87Wide_) { a.low << (n - 64), 0 } : (X87Wide_) { a.high << n | a.low >> 1 >> (63 - n), a.low << n };
}
static inline X87Wide_ x87Right_(X87Wide_ a, unsigned n) {
	return n > 63 ? (X87Wide_) { 0, a.high >> (n - 64) } : (X87Wide_) { a.high >> n, a.low >> n | a.high << 1 << (63 - n) };
}
static inline X87Wide_ x87Product_(uint64_t a, uint64_t b) {
#if defined(__SIZEOF_INT128__) && !defined(X87_HALVES)
	unsigned __int128 const all = (unsigned __int128) a * b;
	return (X87Wide_) { (uint64_t) (all >> 64), (uint64_t) all };
#else
	uint64_t const al = (uint32_t) a, ah = a >> 32, bl = (uint32_t) b, bh = b >> 32;
	uint64_t const low = al * bl, one = ah * bl + (low >> 32), other = al * bh + (uint32_t) one;
	return (X87Wide_) { ah * bh + (one >> 32) + (other >> 32), other << 32 | (uint32_t) low };
#endif
}
// a / by, which has its first bit set and is more than a's upper half
static inline uint64_t x87Quotient_(X87Wide_ a, uint64_t by) {
#if defined(__SIZEOF_INT128__) && !defined(X87_HALVES)
	return (uint64_t) (((unsigned __int128) a.high << 64 | a.low) / by);
#else
	// In two halves, each tried with the divisor's first 32 bits and made less if that was too much
	uint64_t const top = by >> 32, bottom = (uint32_t) by;
	uint64_t rest = a.high, quotient = 0;
	for (unsigned n = 0; n < 2; n++) {
		uint64_t const next = n ? (uint32_t) a.low : a.low >> 32;
		uint64_t part = rest / top, left = rest % top;
		while (part >> 32 || part * bottom > (left << 32 | next)) {
			part--;
			left += top;
			if (left >> 32) {
				break;
			}
		}
		rest = (rest << 32 | next) - part * by;
		quotient = quotient << 32 | part;
	}
	return quotient;
#endif
}

enum { X87_I = 1, X87_D = 2, X87_Z = 4, X87_O = 8, X87_U = 16, X87_P = 32, X87_SF = 64, X87_ES = 128 };
enum { X87_C0 = 0x100, X87_C1 = 0x200, X87_C2 = 0x400, X87_C3 = 0x4000, X87_BUSY = 0x8000 };
enum { X87_NEAREST, X87_DOWN, X87_UP, X87_CHOP };
enum { X87_MOST = 16383, X87_LEAST = -16382, X87_WRAP = 24576 };

struct X87Real { uint64_t m; uint16_t se; };   // as in a register: the significand, and the sign with the exponent
enum X87Kind { X87_ZERO, X87_FINITE, X87_INFINITE, X87_QUIET, X87_SIGNALING, X87_UNSUPPORTED };
struct X87Number {
	uint64_t m;                      // of a finite one, with its first bit set: the value is m * 2^(e - 63)
	int32_t e;
	bool minus, small;               // small: it was a denormal one
	uint8_t kind;
};
static struct X87Real const x87Indefinite_ = { 0xc000000000000000, 0xffff };

// What the instruction being run has met: its exceptions, its condition codes and which it sets, and how the last rounding went
static struct { unsigned met, codes, sets; bool inexact, up; } x87Now_;

static inline void x87Begin_(void) {
	x87Now_.met = x87Now_.codes = 0;
	x87Now_.sets = X87_C1;
	x87Now_.up = x87Now_.inexact = false;
}
static inline void x87Codes_(unsigned sets, unsigned codes) { x87Now_.sets = sets | X87_C1; x87Now_.codes = codes; }
static inline bool x87Masked_(unsigned exceptions) { return !(exceptions & ~x86.fpu.control & 0x3f); }
// Whether the instruction is done with: not when its operands were an exception that isn't masked
static inline bool x87Goes_(void) { return x87Masked_(x87Now_.met & (X87_I | X87_D | X87_Z)); }
// Whether a number goes to memory: a result that doesn't fit isn't stored unless that is masked
static inline bool x87Stores_(void) { return x87Masked_(x87Now_.met & ~(unsigned) X87_P); }
static inline void x87Summary_(void) {
	bool const error = !x87Masked_(x86.fpu.status);
	x86.fpu.status = (uint16_t) ((x86.fpu.status & ~(X87_ES | X87_BUSY)) | (error ? X87_ES | X87_BUSY : 0));
	x86.fpu.ignored = error && x86.fpu.ignored;
}
static inline void x87End_(void) {
	if (__builtin_expect(!x87Goes_(), 0)) {
		// (It never came to a result that was rounded)
		x87Now_.met &= X87_I | X87_D | X87_Z | X87_SF;
		x87Now_.up = x87Now_.up && x87Now_.met & X87_SF;
	}
	x86.fpu.status = (uint16_t) ((x86.fpu.status & ~x87Now_.sets) | x87Now_.codes | (x87Now_.up ? X87_C1 : 0) | x87Now_.met);
	if (__builtin_expect(x87Now_.met & ~(unsigned) X87_P || x86.fpu.status & X87_ES || !(x86.fpu.control & X87_P), 0)) {
		x87Summary_();
	}
}

// --- The stack

static inline unsigned x87Place_(unsigned n) { return ((x86.fpu.status >> 11) + n) & 7; }
static inline void x87Turn_(unsigned by) { x86.fpu.status = (uint16_t) ((x86.fpu.status & ~0x3800) | ((x86.fpu.status + (by << 11)) & 0x3800)); }
static inline bool x87Has_(unsigned n) { return x86.fpu.used >> x87Place_(n) & 1; }
static inline struct X87Real x87Get_(unsigned n) {
	unsigned const at = x87Place_(n);
	return (struct X87Real) { x86.fpu.m[at], x86.fpu.se[at] };
}
static inline void x87Set_(unsigned n, struct X87Real r) {
	unsigned const at = x87Place_(n);
	x86.fpu.m[at] = r.m;
	x86.fpu.se[at] = r.se;
	x86.fpu.used |= (uint8_t) (1u << at);
}
static inline void x87Pop_(void) {
	x86.fpu.used &= (uint8_t) ~(1u << x87Place_(0));
	x87Turn_(1);
}
// Whether these are there; if not, that is the exception, and what they would have made is the indefinite number
static inline bool x87Needs_(unsigned n) {
	if (__builtin_expect(x87Has_(n), 1)) {
		return true;
	}
	x87Now_.met |= X87_I | X87_SF;
	return false;
}
static inline bool x87NeedsBoth_(unsigned n) { return (x87Has_(0) && x87Has_(n)) || x87Needs_(8) & x87Needs_(n); }
static void x87Push_(struct X87Real r) {
	if (__builtin_expect(x87Has_(7), 0)) {
		x87Now_.met |= X87_I | X87_SF;
		x87Now_.up = true;
		r = x87Indefinite_;
	}
	if (x87Goes_()) {
		x87Turn_(7);
		x87Set_(0, r);
	}
}

// --- Taking numbers apart and putting them together

static inline struct X87Number x87Open_(struct X87Real r) {
	struct X87Number x = { .m = r.m, .e = (r.se & 0x7fff) - X87_MOST, .minus = r.se >> 15, .kind = X87_FINITE };
	if (__builtin_expect(x.e == -X87_MOST, 0)) {
		if (!r.m) {
			x.kind = X87_ZERO;
			return x;
		}
		int const lost = __builtin_clzll(r.m);
		x.m <<= lost;
		x.e = X87_LEAST - lost;
		x.small = true;
	} else if (__builtin_expect(!(r.m >> 63), 0)) {
		x.kind = X87_UNSUPPORTED;
	} else if (__builtin_expect(x.e == X87_MOST + 1, 0)) {
		x.kind = !(r.m << 1) ? X87_INFINITE : r.m >> 62 & 1 ? X87_QUIET : X87_SIGNALING;
	}
	return x;
}
// From memory's formats: the fraction's bits and the exponent's, at the top of 64
static inline struct X87Number x87OpenShort_(uint64_t data, unsigned exponent) {
	unsigned const all = (1u << exponent) - 1, field = (unsigned) (data << 1 >> (64 - exponent));
	uint64_t const fraction = data << (exponent + 1) >> 1;
	struct X87Number x = { .m = fraction | (uint64_t) 1 << 63, .e = (int32_t) field - (int32_t) (all >> 1), .minus = data >> 63, .kind = X87_FINITE };
	if (__builtin_expect(!field, 0)) {
		if (!fraction) {
			x.m = 0;
			x.kind = X87_ZERO;
			return x;
		}
		int const lost = __builtin_clzll(fraction);
		x.m = fraction << lost;
		x.e = 1 - (int32_t) (all >> 1) - lost;
		x.small = true;
	} else if (__builtin_expect(field == all, 0)) {
		x.kind = !fraction ? X87_INFINITE : fraction >> 62 & 1 ? X87_QUIET : X87_SIGNALING;
	}
	return x;
}
static inline struct X87Number x87OpenSingle_(uint32_t data) { return x87OpenShort_((uint64_t) data << 32, 8); }
static inline struct X87Number x87OpenDouble_(uint64_t data) { return x87OpenShort_(data, 11); }
static inline struct X87Number x87OpenInteger_(int64_t data) {
	uint64_t const size = data < 0 ? -(uint64_t) data : (uint64_t) data;
	if (!data) {
		return (struct X87Number) { .kind = X87_ZERO };
	}
	int const lost = __builtin_clzll(size);
	return (struct X87Number) { .m = size << lost, .e = 63 - lost, .minus = data < 0, .kind = X87_FINITE };
}
static inline struct X87Real x87Pack_(bool minus, int32_t e, uint64_t m) { return (struct X87Real) { m, (uint16_t) (minus << 15 | (e + X87_MOST)) }; }
static inline struct X87Real x87Zero_(bool minus) { return (struct X87Real) { 0, (uint16_t) (minus << 15) }; }
static inline struct X87Real x87Infinity_(bool minus) { return x87Pack_(minus, X87_MOST + 1, (uint64_t) 1 << 63); }
// One from memory as it is in a register; a signaling one becomes a quiet one
static struct X87Real x87Load_(struct X87Number x) {
	if (x.kind == X87_ZERO) {
		return x87Zero_(x.minus);
	}
	if (x.kind == X87_FINITE) {
		x87Now_.met |= x.small ? X87_D : 0;
		return x87Pack_(x.minus, x.e, x.m);
	}
	if (x.kind == X87_SIGNALING) {
		x87Now_.met |= X87_I;
		x.m |= (uint64_t) 1 << 62;
	}
	return x87Pack_(x.minus, X87_MOST + 1, x.m);
}

// --- Rounding

// high and low without the last bits of high and low, rounded
static inline uint64_t x87Drop_(uint64_t high, uint64_t low, unsigned drop, bool minus) {
	uint64_t kept, half, rest;
	if (drop == 0) {
		kept = high;
		half = low >> 63;
		rest = low << 1;
	} else if (drop < 64) {
		kept = high >> drop;
		half = high >> (drop - 1) & 1;
		rest = (high & (((uint64_t) 1 << (drop - 1)) - 1)) | low;
	} else {
		kept = 0;
		half = drop == 64 ? high >> 63 : 0;
		rest = drop == 64 ? high << 1 | low : high | low;
	}
	unsigned const way = x86.fpu.control >> 10 & 3;
	x87Now_.inexact = half | rest;
	x87Now_.up = way == X87_NEAREST ? half && (rest || kept & 1) : way != X87_CHOP && x87Now_.inexact && minus == (way == X87_DOWN);
	return kept + x87Now_.up;
}
// A number in a format of so many bits and exponents up to most; m's first bit is the units', and it is clear in a denormal one, whose
// exponent is the one below the least. away: it goes to memory, where one that doesn't fit isn't made to
struct X87Fitted { uint64_t m; int32_t e; };
static struct X87Fitted x87Fit_(bool minus, int32_t e, uint64_t high, uint64_t low, unsigned bits, int32_t most, bool away) {
	unsigned const spare = 64 - bits;
	int32_t const least = 1 - most;
	uint64_t const first = (uint64_t) 1 << 63;
	uint64_t m = x87Drop_(high, low, spare, minus) << spare;
	int32_t to = e;
	if (!(m >> 63)) {                // (it was all ones)
		m = first;
		to++;
	}
	if (__builtin_expect(to > most, 0)) {
		if (!x87Masked_(X87_O)) {
			x87Now_.met |= X87_O | (x87Now_.inexact && !away ? X87_P : 0);
			x87Now_.up = x87Now_.up && !away;
			to -= away ? 0 : X87_WRAP;
			if (to <= most || away) {
				return (struct X87Fitted) { m, to };
			}
			x87Now_.met |= X87_P;
			x87Now_.up = true;
			return (struct X87Fitted) { first, most + 1 };
		}
		unsigned const way = x86.fpu.control >> 10 & 3;
		bool const infinite = way == X87_NEAREST || (way != X87_CHOP && minus == (way == X87_DOWN));
		x87Now_.met |= X87_O | X87_P;
		x87Now_.up = infinite;
		return infinite ? (struct X87Fitted) { first, most + 1 } : (struct X87Fitted) { ~(uint64_t) 0 << spare, most };
	}
	if (__builtin_expect(to < least, 0)) {
		if (!x87Masked_(X87_U)) {
			x87Now_.met |= X87_U | (x87Now_.inexact && !away ? X87_P : 0);
			x87Now_.up = x87Now_.up && !away;
			to += away ? 0 : X87_WRAP;
			if (to >= least || away) {
				return (struct X87Fitted) { m, to };
			}
			x87Now_.met |= X87_P;
			x87Now_.up = false;
			return (struct X87Fitted) { 0, least - 1 };
		}
		uint32_t const drop = (uint32_t) (least - e) + spare;
		m = x87Drop_(high, low, drop < 65 ? drop : 65, minus) << spare;
		x87Now_.met |= x87Now_.inexact ? X87_U | X87_P : 0;
		return (struct X87Fitted) { m, m >> 63 ? least : least - 1 };
	}
	x87Now_.met |= x87Now_.inexact ? X87_P : 0;
	return (struct X87Fitted) { m, to };
}
static inline struct X87Real x87Round_(bool minus, int32_t e, uint64_t high, uint64_t low, unsigned bits) {
	struct X87Fitted const f = x87Fit_(minus, e, high, low, bits, X87_MOST, false);
	return x87Pack_(minus, f.e, f.m);
}
// The bits the control word asks for: 24, 53 or 64
static inline unsigned x87Bits_(void) {
	static uint8_t const bits[4] = { 24, 64, 53, 64 };
	return bits[x86.fpu.control >> 8 & 3];
}

// --- NaNs

static struct X87Real x87Quiet_(struct X87Number const* x) { return x87Pack_(x->minus, X87_MOST + 1, x->m | (uint64_t) 1 << 62); }
static struct X87Real x87Invalid_(void) {
	x87Now_.met |= X87_I;
	return x87Indefinite_;
}
static inline bool x87Odd_(struct X87Number const* x) { return x->kind >= X87_QUIET; }
static struct X87Real x87Nan_(struct X87Number const* x) {
	x87Now_.met |= x->kind != X87_QUIET ? X87_I : 0;
	return x->kind == X87_UNSUPPORTED ? x87Indefinite_ : x87Quiet_(x);
}
// Of two, one of them a NaN: a quiet one before a signaling one, then the larger
static struct X87Real x87Nans_(struct X87Number const* a, struct X87Number const* b) {
	if (a->kind == X87_UNSUPPORTED || b->kind == X87_UNSUPPORTED) {
		return x87Invalid_();
	}
	x87Now_.met |= a->kind == X87_SIGNALING || b->kind == X87_SIGNALING ? X87_I : 0;
	if (!x87Odd_(a) || !x87Odd_(b)) {
		return x87Quiet_(x87Odd_(a) ? a : b);
	}
	if (a->kind != b->kind) {
		return x87Quiet_(a->kind == X87_QUIET ? a : b);
	}
	return x87Quiet_(a->m > b->m || (a->m == b->m && !a->minus) ? a : b);
}

// --- Arithmetic

static struct X87Real x87Add_(struct X87Number a, struct X87Number b) {
	if (a.kind == X87_INFINITE || b.kind == X87_INFINITE) {
		return a.kind == b.kind && a.minus != b.minus ? x87Invalid_() : x87Infinity_(a.kind == X87_INFINITE ? a.minus : b.minus);
	}
	bool const down = (x86.fpu.control >> 10 & 3) == X87_DOWN;
	if (a.kind == X87_ZERO || b.kind == X87_ZERO) {
		if (a.kind == b.kind) {
			return x87Zero_(a.minus == b.minus ? a.minus : down);
		}
		a = a.kind == X87_ZERO ? b : a;
		return x87Round_(a.minus, a.e, a.m, 0, x87Bits_());
	}
	if (a.e < b.e || (a.e == b.e && a.m < b.m)) {
		struct X87Number const other = a;
		a = b;
		b = other;
	}
	uint32_t const apart = (uint32_t) (a.e - b.e);
	X87Wide_ const large = { a.m >> 1, a.m << 63 }, whole = { b.m >> 1, b.m << 63 };
	X87Wide_ little = { 0, 1 };
	if (apart < 127) {
		little = x87Right_(whole, apart);
		little.low |= apart && x87Any_(x87Left_(whole, 128 - apart));
	}
	X87Wide_ sum = a.minus == b.minus ? x87Plus_(large, little) : x87Minus_(large, little);
	if (!x87Any_(sum)) {
		return x87Zero_(down);
	}
	int const lost = sum.high ? __builtin_clzll(sum.high) : 64 + __builtin_clzll(sum.low);
	sum = x87Left_(sum, (unsigned) lost);
	return x87Round_(a.minus, a.e + 1 - lost, sum.high, sum.low, x87Bits_());
}
static struct X87Real x87Multiply_(struct X87Number a, struct X87Number b) {
	bool const minus = a.minus != b.minus;
	if (a.kind != X87_FINITE || b.kind != X87_FINITE) {
		if (a.kind == X87_INFINITE || b.kind == X87_INFINITE) {
			return a.kind == X87_ZERO || b.kind == X87_ZERO ? x87Invalid_() : x87Infinity_(minus);
		}
		return x87Zero_(minus);
	}
	X87Wide_ product = x87Product_(a.m, b.m);
	unsigned const lost = !(product.high >> 63);
	product = x87Left_(product, lost);
	return x87Round_(minus, a.e + b.e + 1 - (int32_t) lost, product.high, product.low, x87Bits_());
}
static struct X87Real x87Divide_(struct X87Number a, struct X87Number b) {
	bool const minus = a.minus != b.minus;
	if (a.kind != X87_FINITE || b.kind != X87_FINITE) {
		if (a.kind == b.kind) {
			return x87Invalid_();
		}
		if (a.kind == X87_INFINITE || b.kind == X87_ZERO) {
			x87Now_.met = a.kind == X87_FINITE ? X87_Z : x87Now_.met;
			return x87Infinity_(minus);
		}
		return x87Zero_(minus);
	}
	bool const less = a.m < b.m;
	X87Wide_ const over = less ? x87Wide_(a.m, 0) : x87Wide_(a.m >> 1, a.m << 63);
	uint64_t const quotient = x87Quotient_(over, b.m), rest = over.low - quotient * b.m;
	return x87Round_(minus, a.e - b.e - less, quotient, (uint64_t) (rest >= b.m - rest) << 63 | (rest && rest != b.m - rest), x87Bits_());
}
static struct X87Real x87Root_(struct X87Number a) {
	if (x87Odd_(&a)) {
		return x87Nan_(&a);
	}
	if (a.kind == X87_ZERO) {
		return x87Zero_(a.minus);
	}
	if (a.minus) {
		return x87Invalid_();
	}
	if (a.kind == X87_INFINITE) {
		return x87Infinity_(false);
	}
	x87Now_.met |= a.small ? X87_D : 0;
	// A bit of the root at a time, from two of the number's
	X87Wide_ rest = { 0, 0 };
	X87Wide_ left = a.e & 1 ? x87Wide_(a.m, 0) : x87Wide_(a.m >> 1, a.m << 63);
	uint64_t root = 0;
	for (unsigned n = 0; n < 64; n++) {
		rest = x87Left_(rest, 2);
		rest.low |= left.high >> 62;
		left = x87Left_(left, 2);
		X87Wide_ const trial = { root >> 62, root << 2 | 1 };
		root <<= 1;
		if (!x87Less_(rest, trial)) {
			rest = x87Minus_(rest, trial);
			root |= 1;
		}
	}
	return x87Round_(false, a.e >> 1, root, (uint64_t) x87Less_(x87Wide_(0, root), rest) << 63 | x87Any_(rest), x87Bits_());
}

// The comparisons' C3, C2 and C0. quiet: a quiet NaN is no exception
static unsigned x87Compare_(struct X87Number a, struct X87Number b, bool quiet) {
	if (x87Odd_(&a) || x87Odd_(&b)) {
		x87Now_.met |= !quiet || a.kind > X87_QUIET || b.kind > X87_QUIET ? X87_I : 0;
		return X87_C3 | X87_C2 | X87_C0;
	}
	x87Now_.met |= a.small || b.small ? X87_D : 0;
	if (a.kind == X87_ZERO && b.kind == X87_ZERO) {
		return X87_C3;
	}
	if (a.kind == X87_ZERO || b.kind == X87_ZERO || a.minus != b.minus) {
		return (b.kind == X87_ZERO ? a.minus : !b.minus) ? X87_C0 : 0;
	}
	if (a.kind == b.kind && (a.kind == X87_INFINITE || (a.e == b.e && a.m == b.m))) {
		return X87_C3;
	}
	bool const less = a.kind != b.kind ? b.kind == X87_INFINITE : a.e != b.e ? a.e < b.e : a.m < b.m;
	return less != a.minus ? X87_C0 : 0;
}

// The eight operations of an instruction's middle bits but the comparisons, which are 2 and 3
static struct X87Real x87Operate_(unsigned op, struct X87Number a, struct X87Number b) {
	if (__builtin_expect(x87Odd_(&a) || x87Odd_(&b), 0)) {
		return x87Nans_(&a, &b);
	}
	x87Now_.met |= a.small || b.small ? X87_D : 0;
	switch (op) {
	case 0: return x87Add_(a, b);
	case 1: return x87Multiply_(a, b);
	case 4: b.minus = !b.minus; return x87Add_(a, b);
	case 5: a.minus = !a.minus; return x87Add_(b, a);
	case 6: return x87Divide_(a, b);
	default: return x87Divide_(b, a);
	}
}

// --- Whole numbers

// A finite one's size as a whole number, which has to be less than 2^64
static inline uint64_t x87Whole_(struct X87Number const* a) {
	int32_t const drop = 63 - a->e;
	return x87Drop_(a->m, 0, drop < 65 ? (unsigned) drop : 65, a->minus);
}
static struct X87Real x87RoundWhole_(struct X87Number a) {
	if (x87Odd_(&a)) {
		return x87Nan_(&a);
	}
	if (a.kind != X87_FINITE) {
		return a.kind == X87_ZERO ? x87Zero_(a.minus) : x87Infinity_(a.minus);
	}
	x87Now_.met |= a.small ? X87_D : 0;
	if (a.e >= 63) {
		return x87Pack_(a.minus, a.e, a.m);
	}
	uint64_t const whole = x87Whole_(&a);
	x87Now_.met |= x87Now_.inexact ? X87_P : 0;
	if (!whole) {
		return x87Zero_(a.minus);
	}
	int const lost = __builtin_clzll(whole);
	return x87Pack_(a.minus, 63 - lost, whole << lost);
}
// As an integer of so many bits; what has no place there is the least there is
static int64_t x87Integer_(struct X87Number a, unsigned bits) {
	uint64_t const limit = (uint64_t) 1 << (bits - 1);
	if (a.kind == X87_ZERO) {
		return 0;
	}
	if (a.kind == X87_FINITE && a.e < 64) {
		uint64_t const whole = x87Whole_(&a);
		if (whole < limit || (a.minus && whole == limit)) {
			x87Now_.met |= x87Now_.inexact ? X87_P : 0;
			return (int64_t) (a.minus ? -whole : whole);
		}
	}
	x87Now_.up = false;
	x87Now_.met |= X87_I;
	return (int64_t) -limit;
}
// The top as memory has it in 32 or 64 bits
static uint64_t x87Short_(bool there, bool twice) {
	unsigned const bits = twice ? 53 : 24, exponent = twice ? 11 : 8;
	int32_t const most = twice ? 1023 : 127;
	struct X87Number const a = x87Open_(there ? x87Get_(0) : x87Indefinite_);
	struct X87Fitted f = { 0, -most };
	bool minus = a.minus;
	if (a.kind == X87_FINITE) {
		f = x87Fit_(a.minus, a.e, a.m, 0, bits, most, true);
	} else if (a.kind == X87_INFINITE) {
		f = (struct X87Fitted) { a.m, most + 1 };
	} else if (a.kind != X87_ZERO) {
		struct X87Real const r = x87Nan_(&a);
		minus = r.se >> 15;
		f = (struct X87Fitted) { r.m, most + 1 };
	}
	uint64_t const data = (uint64_t) minus << 63 | (uint64_t) (uint32_t) (f.e + most) << (63 - exponent) | f.m << 1 >> (exponent + 1);
	return twice ? data : data >> 32;
}
// Eighteen decimal digits, and the sign in a byte of its own
static void x87Decimal_(struct X87Number a, uint8_t* data) {
	uint64_t whole = 0;
	bool fits = a.kind == X87_ZERO;
	if (a.kind == X87_FINITE && a.e < 64) {
		whole = x87Whole_(&a);
		fits = whole < 1000000000000000000;
	}
	if (!fits) {
		static uint8_t const none[10] = { 0, 0, 0, 0, 0, 0, 0, 0xc0, 0xff, 0xff };
		memcpy(data, none, 10);
		x87Now_.up = false;
		x87Now_.met |= X87_I;
		return;
	}
	x87Now_.met |= x87Now_.inexact ? X87_P : 0;
	for (unsigned n = 0; n < 9; n++) {
		data[n] = (uint8_t) (whole % 10 | whole / 10 % 10 << 4);
		whole /= 100;
	}
	data[9] = a.minus ? 0x80 : 0;
}
static struct X87Real x87FromDecimal_(const uint8_t* data) {
	uint64_t whole = 0;
	for (unsigned n = 9; n-- > 0;) {
		whole = whole * 100 + (data[n] >> 4) * 10u + (data[n] & 15);
	}
	bool const minus = data[9] >> 7;
	if (!whole) {
		return x87Zero_(minus);
	}
	int const lost = __builtin_clzll(whole);
	return x87Pack_(minus, 63 - lost, whole << lost);
}

// --- The remainder, scaling and taking apart

// A finite one as it was
static struct X87Real x87Same_(struct X87Number const* a) {
	uint64_t const m = a->small ? a->m >> (X87_LEAST - a->e) : a->m;
	return x87Pack_(a->minus, !a->small ? a->e : m >> 63 ? X87_LEAST : X87_LEAST - 1, m);
}

// What is left of a after b as many times as go in it, or with nearest the nearest number of times. Exponents 64 or more apart take
// more than one instruction, each of which takes off 33 to 64 bits
static struct X87Real x87Remainder_(struct X87Number a, struct X87Number b, bool nearest) {
	x87Codes_(X87_C2, 0);
	if (x87Odd_(&a) || x87Odd_(&b)) {
		return x87Nans_(&a, &b);
	}
	if (a.kind == X87_INFINITE || b.kind == X87_ZERO) {
		return x87Invalid_();
	}
	x87Now_.met |= a.small || b.small ? X87_D : 0;
	if (!x87Goes_()) {
		return x87Indefinite_;
	}
	x87Now_.sets |= X87_C0 | X87_C3;
	if (a.kind == X87_ZERO) {
		return x87Zero_(a.minus);
	}
	if (b.kind == X87_INFINITE) {
		return x87Same_(&a);
	}
	int32_t const apart = a.e - b.e;
	if (apart < -1 || (apart < 0 && !nearest)) {
		return x87Round_(a.minus, a.e, a.m, 0, 64);
	}
	bool const whole = apart < 64;
	uint32_t const steps = apart < 0 ? 0 : whole ? (uint32_t) apart + 1 : ((uint32_t) apart & 31) + 33;
	uint64_t rest = a.m, times = 0;
	for (uint32_t n = 0; n < steps; n++) {
		bool const more = n && rest >> 63;
		rest <<= n != 0;
		times <<= 1;
		if (more || rest >= b.m) {
			rest -= b.m;
			times |= 1;
		}
	}
	int32_t e = a.e - (int32_t) (steps ? steps - 1 : 0);
	bool minus = a.minus;
	if (whole && nearest) {
		// (Half as large, it is nearer to the next only when it is more than the divisor itself)
		bool const more = apart < 0 ? rest > b.m : rest > b.m - rest || (rest == b.m - rest && times & 1);
		if (more) {
			rest = (b.m << (apart < 0)) - rest;
			minus = !minus;
			times++;
		}
	}
	if (whole) {
		x87Now_.codes = (times & 4 ? X87_C0 : 0) | (times & 2 ? X87_C3 : 0) | (times & 1 ? X87_C1 : 0);
	} else {
		x87Now_.codes = X87_C2;
	}
	if (!rest) {
		return x87Zero_(a.minus);
	}
	int const lost = __builtin_clzll(rest);
	struct X87Real const r = x87Round_(minus, e - lost, rest << lost, 0, 64);
	x87Now_.up = false;
	return r;
}
static struct X87Real x87Scale_(struct X87Number a, struct X87Number b) {
	if (x87Odd_(&a) || x87Odd_(&b)) {
		return x87Nans_(&a, &b);
	}
	if (b.kind == X87_INFINITE) {
		if (a.kind == (b.minus ? X87_INFINITE : X87_ZERO)) {
			return x87Invalid_();
		}
		x87Now_.met |= a.small ? X87_D : 0;
		return b.minus ? x87Zero_(a.minus) : x87Infinity_(a.minus);
	}
	x87Now_.met |= a.small || b.small ? X87_D : 0;
	if (a.kind != X87_FINITE) {
		return a.kind == X87_ZERO ? x87Zero_(a.minus) : x87Infinity_(a.minus);
	}
	if (b.kind == X87_ZERO) {
		return x87Same_(&a);
	}
	int32_t by = b.e < 0 ? 0 : b.e > 16 ? 1 << 17 : (int32_t) (b.m >> (63 - b.e));
	by = b.minus ? -by : by;
	return x87Round_(a.minus, a.e + by, a.m, 0, 64);
}

// --- The transcendental ones. A number is m * 2^(e - 127), m's first bit set; what a series gives is a fraction of 127 bits

struct X87Long { X87Wide_ m; int32_t e; };

static inline X87Wide_ x87High_(X87Wide_ a, X87Wide_ b) {
	X87Wide_ const one = x87Product_(a.high, b.low), other = x87Product_(a.low, b.high);
	uint64_t const low = x87Product_(a.low, b.low).high;
	X87Wide_ const middle = x87Plus_(x87Plus_(x87Wide_(0, one.low), x87Wide_(0, other.low)), x87Wide_(0, low));
	return x87Plus_(x87Plus_(x87Product_(a.high, b.high), x87Wide_(0, one.high)), x87Plus_(x87Wide_(0, other.high), x87Wide_(0, middle.high)));
}
static inline X87Wide_ x87Part_(X87Wide_ a, X87Wide_ b) { return x87Left_(x87High_(a, b), 1); }
static inline struct X87Long x87Normal_(X87Wide_ m, int32_t e) {
	int const lost = m.high ? __builtin_clzll(m.high) : m.low ? 64 + __builtin_clzll(m.low) : 0;
	return (struct X87Long) { x87Left_(m, (unsigned) lost), e - lost };
}
static inline struct X87Long x87LongOf_(struct X87Number const* a) { return (struct X87Long) { { a->m, 0 }, a->e }; }
static inline struct X87Long x87Times_(struct X87Long a, struct X87Long b) { return x87Normal_(x87High_(a.m, b.m), a.e + b.e + 1); }
static struct X87Long x87Over_(struct X87Long a, struct X87Long b) {
	bool const less = x87Less_(a.m, b.m);
	X87Wide_ rest = less ? a.m : x87Minus_(a.m, b.m), quotient = { 0, !less };
	for (unsigned n = 0; n < 127u + less; n++) {
		bool const more = rest.high >> 63;
		rest = x87Left_(rest, 1);
		quotient = x87Left_(quotient, 1);
		if (more || !x87Less_(rest, b.m)) {
			rest = x87Minus_(rest, b.m);
			quotient.low |= 1;
		}
	}
	return (struct X87Long) { quotient, a.e - b.e - less };
}
static inline X87Wide_ x87Shifted_(X87Wide_ a, int32_t down) { return down > 127 ? x87Wide_(0, 0) : x87Right_(a, (unsigned) down); }
static inline X87Wide_ x87Fraction_(struct X87Long a) { return x87Shifted_(a.m, -a.e); }   // (one less than 2)
static inline X87Wide_ x87Square_(struct X87Long a) { return x87Shifted_(x87High_(a.m, a.m), -(2 * a.e + 1)); }
static struct X87Real x87Result_(bool minus, struct X87Long a) {
	struct X87Real const r = x87Round_(minus, a.e, a.m.high, a.m.low, 64);
	x87Now_.met |= X87_P | (r.se & 0x7fff ? 0 : X87_U);
	return r;
}

// Both of an angle up to pi / 4
static struct X87Long x87Sine_(struct X87Long a) {
	static X87Wide_ const by[14] = {      // 1 / (2 * 3), 1 / (4 * 5)...
		{ 0x1555555555555555, 0x5555555555555555 }, { 0x0666666666666666, 0x6666666666666666 }, { 0x030c30c30c30c30c, 0x30c30c30c30c30c3 },
		{ 0x01c71c71c71c71c7, 0x1c71c71c71c71c71 }, { 0x0129e4129e4129e4, 0x129e4129e4129e41 }, { 0x00d20d20d20d20d2, 0x0d20d20d20d20d20 },
		{ 0x009c09c09c09c09c, 0x09c09c09c09c09c0 }, { 0x0078787878787878, 0x7878787878787878 }, { 0x005fd017f405fd01, 0x7f405fd017f405fd },
		{ 0x004e04e04e04e04e, 0x04e04e04e04e04e0 }, { 0x0040c246d47d7869, 0x3bb3194be3ab0103 }, { 0x00369d0369d0369d, 0x0369d0369d0369d0 },
		{ 0x002ead958402ead9, 0x58402ead958402ea }, { 0x00285acc4baa3f0d, 0xdf363a0285acc4ba },
	};
	X87Wide_ const square = x87Square_(a);
	X87Wide_ g = x87One_;
	for (unsigned n = 14; n-- > 0;) {
		g = x87Minus_(x87One_, x87Part_(x87Part_(square, g), by[n]));
	}
	return x87Normal_(x87High_(a.m, g), a.e + 1);
}
static struct X87Long x87Cosine_(struct X87Long a) {
	static X87Wide_ const by[14] = {      // 1 / (1 * 2), 1 / (3 * 4)...
		{ 0x4000000000000000, 0x0000000000000000 }, { 0x0aaaaaaaaaaaaaaa, 0xaaaaaaaaaaaaaaaa }, { 0x0444444444444444, 0x4444444444444444 },
		{ 0x0249249249249249, 0x2492492492492492 }, { 0x016c16c16c16c16c, 0x16c16c16c16c16c1 }, { 0x00f83e0f83e0f83e, 0x0f83e0f83e0f83e0 },
		{ 0x00b40b40b40b40b4, 0x0b40b40b40b40b40 }, { 0x0088888888888888, 0x8888888888888888 }, { 0x006b15c06b15c06b, 0x15c06b15c06b15c0 },
		{ 0x00563b48c20563b4, 0x8c20563b48c20563 }, { 0x0046ed29011bb4a4, 0x046ed29011bb4a40 }, { 0x003b5cc0ed7303b5, 0xcc0ed7303b5cc0ed },
		{ 0x0032698cff3659cc, 0x032698cff3659cc0 }, { 0x002b580ad602b580, 0xad602b580ad602b5 },
	};
	X87Wide_ const square = x87Square_(a);
	X87Wide_ g = x87One_;
	for (unsigned n = 14; n-- > 0;) {
		g = x87Minus_(x87One_, x87Part_(x87Part_(square, g), by[n]));
	}
	return x87Normal_(g, 0);
}
// An angle less than 2^63 as what is left of it at the nearest quarter turn, and which that is
static struct X87Long x87Quarter_(struct X87Number a, unsigned* quarter, bool* minus) {
	*quarter = 0;
	*minus = false;
	if (a.e < -1) {
		return x87LongOf_(&a);
	}
	X87Wide_ const half = { 0xc, 0x90fdaa22168c234c };   // half of pi, times 2^67
	X87Wide_ rest = { 0, a.m };
	for (int32_t n = 0; n < a.e + 4; n++) {
		rest = x87Left_(rest, 1);
		*quarter <<= 1;
		if (!x87Less_(rest, half)) {
			rest = x87Minus_(rest, half);
			*quarter |= 1;
		}
	}
	if (x87Less_(half, x87Left_(rest, 1))) {
		rest = x87Minus_(half, rest);
		*minus = true;
		++*quarter;
	}
	return x87Normal_(rest, 60);
}
enum X87Turned { X87_SINE, X87_COSINE, X87_TANGENT, X87_BOTH };
// What the four trigonometric instructions do with the top; false when there's nothing to push after it
static bool x87Turned_(enum X87Turned what, struct X87Number a, struct X87Real* top, struct X87Real* then) {
	x87Codes_(X87_C2, 0);
	bool const two = what >= X87_TANGENT;
	struct X87Real const one = x87Pack_(false, 0, (uint64_t) 1 << 63);
	if (x87Odd_(&a) || a.kind == X87_INFINITE) {
		*top = *then = a.kind == X87_INFINITE ? x87Invalid_() : x87Nan_(&a);
		return two;
	}
	if (a.kind == X87_ZERO) {
		*top = what == X87_COSINE ? one : x87Zero_(a.minus);
		*then = one;
		return two;
	}
	if (a.e >= 63) {
		x87Now_.codes = X87_C2;
		*top = x87Pack_(a.minus, a.e, a.m);
		return false;
	}
	x87Now_.met |= a.small ? X87_D : 0;
	unsigned quarter;
	bool minus;
	struct X87Long const rest = x87Quarter_(a, &quarter, &minus);
	struct X87Long const sine = x87Sine_(rest), cosine = x87Cosine_(rest);
	bool const odd = quarter & 1;
	// The sine is one of the two with a sign, and the cosine the other
	bool const sineMinus = (odd ? false : minus) ^ (quarter >> 1 & 1) ^ a.minus, cosineMinus = (odd ? !minus : false) ^ (quarter >> 1 & 1);
	switch (what) {
	case X87_SINE: *top = x87Result_(sineMinus, odd ? cosine : sine); break;
	case X87_COSINE: *top = x87Result_(cosineMinus, odd ? sine : cosine); break;
	case X87_TANGENT:
		*top = x87Result_(sineMinus != cosineMinus, odd ? x87Over_(cosine, sine) : x87Over_(sine, cosine));
		*then = one;
		break;
	case X87_BOTH:
		*top = x87Result_(sineMinus, odd ? cosine : sine);
		*then = x87Result_(cosineMinus, odd ? sine : cosine);
		break;
	}
	return two;
}

static X87Wide_ const x87Odds_[20] = {   // 1, 1 / 3, 1 / 5...
	{ 0x8000000000000000, 0x0000000000000000 }, { 0x2aaaaaaaaaaaaaaa, 0xaaaaaaaaaaaaaaaa }, { 0x1999999999999999, 0x9999999999999999 },
	{ 0x1249249249249249, 0x2492492492492492 }, { 0x0e38e38e38e38e38, 0xe38e38e38e38e38e }, { 0x0ba2e8ba2e8ba2e8, 0xba2e8ba2e8ba2e8b },
	{ 0x09d89d89d89d89d8, 0x9d89d89d89d89d89 }, { 0x0888888888888888, 0x8888888888888888 }, { 0x0787878787878787, 0x8787878787878787 },
	{ 0x06bca1af286bca1a, 0xf286bca1af286bca }, { 0x0618618618618618, 0x6186186186186186 }, { 0x0590b21642c8590b, 0x21642c8590b21642 },
	{ 0x051eb851eb851eb8, 0x51eb851eb851eb85 }, { 0x04bda12f684bda12, 0xf684bda12f684bda }, { 0x0469ee58469ee584, 0x69ee58469ee58469 },
	{ 0x0421084210842108, 0x4210842108421084 }, { 0x03e0f83e0f83e0f8, 0x3e0f83e0f83e0f83 }, { 0x03a83a83a83a83a8, 0x3a83a83a83a83a83 },
	{ 0x03759f22983759f2, 0x2983759f22983759 }, { 0x0348348348348348, 0x3483483483483483 },
};

// The arctangent of one up to 1
static struct X87Long x87Arc_(struct X87Long a) {
	static X87Wide_ const known[17] = {      // of the sixteenths
		{ 0x0000000000000000, 0x0000000000000000 }, { 0x07fd56edcb3f7a71, 0xb6593c96e071706b }, { 0x0feadd4d5617b6e3, 0x2c897989f3e888ef },
		{ 0x17b97b4bce5b0226, 0x8f6169f103938e91 }, { 0x1f5b75f92c80dd62, 0xadb8f3debef442fd }, { 0x26c4ee6e0fd7979a, 0x716aed26349ebcca },
		{ 0x2dec3283c9bde11c, 0xe2a8c848b73f9121 }, { 0x34c9dd879847f96d, 0x909f257a40079c4e }, { 0x3b58ce0ac3769ed1, 0x5bf9117b2f0ea341 },
		{ 0x4195fa536cc33f15, 0x25b504e5b0d28ae0 }, { 0x47802eaf7bfacfcd, 0xae41af0b32e21ba4 }, { 0x4d17c07338deed10, 0x21137c711027f9de },
		{ 0x525e3e8c9a7b8492, 0x0cd43f9522bed64f }, { 0x5756261c5a6c6040, 0x0a392f179f290385 }, { 0x5c029f15e118cf39, 0xe596d2a90852221f },
		{ 0x606742dc56293320, 0x44eeb16237497d12 }, { 0x6487ed5110b4611a, 0x62633145c06e0e69 },
	};
	unsigned at = 0;
	bool minus = false;
	if (a.e >= -6) {
		X87Wide_ const t = x87Fraction_(a);
		at = (unsigned) ((t.high >> 58) + 1) >> 1;
		if (at) {
			X87Wide_ const near = { (uint64_t) at << 59, 0 };
			minus = x87Less_(t, near);
			X87Wide_ const apart = minus ? x87Minus_(near, t) : x87Minus_(t, near);
			if (!x87Any_(apart)) {
				return x87Normal_(known[at], 0);
			}
			a = x87Over_(x87Normal_(apart, 0), x87Normal_(x87Plus_(x87Right_(x87One_, 1), x87Right_(x87Part_(t, near), 1)), 1));
		}
	}
	X87Wide_ const square = x87Square_(a);
	X87Wide_ g = { 0, 0 };
	for (unsigned n = 12; n-- > 0;) {
		g = x87Minus_(x87Odds_[n], x87Part_(square, g));
	}
	struct X87Long const r = x87Normal_(x87High_(a.m, g), a.e + 1);
	return at ? x87Normal_(minus ? x87Minus_(known[at], x87Fraction_(r)) : x87Plus_(known[at], x87Fraction_(r)), 0) : r;
}
static struct X87Real x87Arctangent_(struct X87Number y, struct X87Number x) {
	if (x87Odd_(&y) || x87Odd_(&x)) {
		return x87Nans_(&x, &y);
	}
	x87Now_.met |= y.small || x.small ? X87_D : 0;
	X87Wide_ const pi = { 0xc90fdaa22168c234, 0xc4c6628b80dc1cd1 };   // (a fraction of 126 bits)
	struct X87Long const quarter = { pi, -1 }, half = { pi, 0 }, whole = { pi, 1 };
	if (y.kind == X87_INFINITE) {
		return x87Result_(y.minus, x.kind != X87_INFINITE ? half : !x.minus ? quarter : x87Normal_(x87Plus_(x87Right_(pi, 2), x87Right_(pi, 1)), 1));
	}
	if (y.kind == X87_ZERO || x.kind == X87_INFINITE) {
		return x.minus ? x87Result_(y.minus, whole) : x87Zero_(y.minus);
	}
	if (x.kind == X87_ZERO) {
		return x87Result_(y.minus, half);
	}
	struct X87Long const up = x87LongOf_(&y), across = x87LongOf_(&x);
	bool const steep = y.e > x.e || (y.e == x.e && y.m > x.m);
	struct X87Long const arc = x87Arc_(steep ? x87Over_(across, up) : x87Over_(up, across));
	if (!steep && !x.minus) {
		return x87Result_(y.minus, arc);
	}
	X87Wide_ const from = steep ? x87Right_(pi, 1) : pi, by = x87Shifted_(arc.m, 1 - arc.e);
	return x87Result_(y.minus, x87Normal_(steep && x.minus ? x87Plus_(from, by) : x87Minus_(from, by), 1));
}

// The logarithm to base 2 of (1 + s) / (1 - s), for a small s
static struct X87Long x87Series_(struct X87Long s) {
	X87Wide_ const square = x87Square_(s);
	X87Wide_ g = { 0, 0 };
	for (unsigned n = 20; n-- > 0;) {
		g = x87Plus_(x87Odds_[n], x87Part_(square, g));
	}
	struct X87Long const twice = { { 0xb8aa3b295c17f0bb, 0xbe87fed0691d3e89 }, 1 };
	return x87Times_(x87Normal_(x87High_(s.m, g), s.e + 1), twice);
}
// y times a logarithm: of m * 2^(e - 63)
static struct X87Real x87Logarithm_(struct X87Number y, uint64_t m, int32_t e) {
	bool const high = m > 0xb504f333f9de6484;
	uint64_t const apart = high ? -m : m - ((uint64_t) 1 << 63);
	int32_t const whole = e + high;
	struct X87Long log = { { 0, 0 }, 0 };
	bool minus = whole < 0;
	if (apart) {
		X87Wide_ const sum = high ? x87Wide_(1, m) : x87Plus_(x87Wide_(0, (uint64_t) 1 << 63), x87Wide_(0, m));
		log = x87Series_(x87Over_(x87Normal_(x87Wide_(0, apart), 127), x87Normal_(sum, 127)));
		minus = whole ? minus : high;
	}
	if (whole) {
		X87Wide_ const size = { (uint64_t) (whole < 0 ? -whole : whole) << 48, 0 }, by = x87Shifted_(log.m, 15 - log.e);
		log = x87Normal_(high == (whole < 0) ? x87Plus_(size, by) : x87Minus_(size, by), 15);
	} else if (!apart) {
		return x87Zero_(y.minus);        // (of 1)
	}
	struct X87Long const r = x87Times_(log, x87LongOf_(&y));
	return x87Result_(minus != y.minus, r);
}
// y * log2(x), or with more y * log2(x + 1)
static struct X87Real x87LogarithmOf_(struct X87Number y, struct X87Number x, bool more) {
	if (x87Odd_(&y) || x87Odd_(&x)) {
		return x87Nans_(&x, &y);
	}
	bool const one = !more && x.kind == X87_FINITE && !x.minus && x.e == 0 && x.m << 1 == 0;
	if (more ? x.kind == X87_INFINITE && x.minus : x.minus && x.kind != X87_ZERO) {
		return x87Invalid_();
	}
	bool const less = more ? x.minus : x.kind == X87_ZERO || (x.kind == X87_FINITE && x.e < 0);   // the logarithm is negative
	if (x.kind == X87_INFINITE || (!more && x.kind == X87_ZERO)) {
		if (y.kind == X87_ZERO) {
			return x87Invalid_();
		}
		x87Now_.met |= x.kind == X87_ZERO && y.kind != X87_INFINITE ? X87_Z : y.small ? X87_D : 0;
		return x87Infinity_(less != y.minus);
	}
	if (y.kind == X87_INFINITE) {
		x87Now_.met |= x.small ? X87_D : 0;
		return one || x.kind == X87_ZERO ? x87Invalid_() : x87Infinity_(less != y.minus);
	}
	x87Now_.met |= y.small || x.small ? X87_D : 0;
	if (y.kind == X87_ZERO || x.kind == X87_ZERO) {
		return x87Zero_(less != y.minus);
	}
	if (!more) {
		return x87Logarithm_(y, x.m, x.e);
	}
	if (x.e < -1) {
		struct X87Long const size = x87LongOf_(&x);
		X87Wide_ const by = x87Shifted_(size.m, 1 - x.e), two = x87One_;
		struct X87Long const r = x87Times_(x87Series_(x87Over_(size, x87Normal_(x.minus ? x87Minus_(two, by) : x87Plus_(two, by), 1))), x87LongOf_(&y));
		return x87Result_(x.minus != y.minus, r);
	}
	// (Beyond what the manual lets it be given)
	if (x.minus && x.e >= 0) {
		x87Now_.met |= X87_P;
		return x87Pack_(x.minus, x.e, x.m);
	}
	if (x.e > 64) {
		return x87Logarithm_(y, x.m, x.e);
	}
	X87Wide_ const size = x87Left_(x87Wide_(0, x.m), x.e < 0 ? 61 : 62);
	int32_t const e = x.e < 0 ? 0 : x.e;
	X87Wide_ const unit = x87Right_(x87Wide_((uint64_t) 1 << 61, 0), (unsigned) e);
	struct X87Long const sum = x87Normal_(x.minus ? x87Minus_(unit, size) : x87Plus_(unit, size), e + 2);
	return x87Logarithm_(y, sum.m.high, sum.e);
}
// 2^x - 1, for x from -1 to 1
static struct X87Real x87Power2_(struct X87Number a) {
	if (x87Odd_(&a)) {
		return x87Nan_(&a);
	}
	if (a.kind != X87_FINITE) {
		return a.kind == X87_ZERO ? x87Zero_(a.minus) : a.minus ? x87Pack_(true, 0, (uint64_t) 1 << 63) : x87Infinity_(false);
	}
	x87Now_.met |= a.small ? X87_D : 0;
	if (a.e >= 0) {                  // (more than 1 isn't defined, and stays as it is)
		x87Now_.met |= X87_P;
		return a.minus && a.e == 0 && a.m << 1 == 0 ? x87Pack_(true, -1, (uint64_t) 1 << 63) : x87Pack_(a.minus, a.e, a.m);
	}
	static X87Wide_ const by[26] = {      // 1 / 2, 1 / 3...
		{ 0x4000000000000000, 0x0000000000000000 }, { 0x2aaaaaaaaaaaaaaa, 0xaaaaaaaaaaaaaaaa }, { 0x2000000000000000, 0x0000000000000000 },
		{ 0x1999999999999999, 0x9999999999999999 }, { 0x1555555555555555, 0x5555555555555555 }, { 0x1249249249249249, 0x2492492492492492 },
		{ 0x1000000000000000, 0x0000000000000000 }, { 0x0e38e38e38e38e38, 0xe38e38e38e38e38e }, { 0x0ccccccccccccccc, 0xcccccccccccccccc },
		{ 0x0ba2e8ba2e8ba2e8, 0xba2e8ba2e8ba2e8b }, { 0x0aaaaaaaaaaaaaaa, 0xaaaaaaaaaaaaaaaa }, { 0x09d89d89d89d89d8, 0x9d89d89d89d89d89 },
		{ 0x0924924924924924, 0x9249249249249249 }, { 0x0888888888888888, 0x8888888888888888 }, { 0x0800000000000000, 0x0000000000000000 },
		{ 0x0787878787878787, 0x8787878787878787 }, { 0x071c71c71c71c71c, 0x71c71c71c71c71c7 }, { 0x06bca1af286bca1a, 0xf286bca1af286bca },
		{ 0x0666666666666666, 0x6666666666666666 }, { 0x0618618618618618, 0x6186186186186186 }, { 0x05d1745d1745d174, 0x5d1745d1745d1745 },
		{ 0x0590b21642c8590b, 0x21642c8590b21642 }, { 0x0555555555555555, 0x5555555555555555 }, { 0x051eb851eb851eb8, 0x51eb851eb851eb85 },
		{ 0x04ec4ec4ec4ec4ec, 0x4ec4ec4ec4ec4ec4 }, { 0x04bda12f684bda12, 0xf684bda12f684bda },
	};
	struct X87Long const t = x87Times_(x87LongOf_(&a), (struct X87Long) { { 0xb17217f7d1cf79ab, 0xc9e3b39803f2f6af }, -1 });
	X87Wide_ const z = x87Fraction_(t);
	X87Wide_ g = x87One_;
	for (unsigned n = 26; n-- > 0;) {
		X87Wide_ const next = x87Part_(x87Part_(z, by[n]), g);
		g = a.minus ? x87Minus_(x87One_, next) : x87Plus_(x87One_, next);
	}
	return x87Result_(a.minus, x87Normal_(x87High_(t.m, g), t.e + 1));
}

// --- The instructions without memory: op is the first byte's last three bits, and byte the second. What it takes in clocks, or 0
// if there is no such instruction

static struct X87Number x87At_(unsigned n) { return x87Open_(x87Get_(n)); }
// The result goes to a register, unless what the operands were stops it
static inline bool x87Give_(unsigned to, struct X87Real r) {
	bool const goes = x87Goes_();
	if (goes) {
		x87Set_(to, r);
	}
	return goes;
}
static void x87CompareWith_(bool there, struct X87Number b, bool quiet, unsigned pops) {
	unsigned codes = X87_C3 | X87_C2 | X87_C0;
	if (there) {
		codes = x87Compare_(x87At_(0), b, quiet);
	}
	x87Codes_(X87_C3 | X87_C2 | X87_C0, codes);
	if (x87Goes_()) {
		while (pops--) {
			x87Pop_();
		}
	}
}
static unsigned x87Constant_(unsigned n) {
	static struct { uint64_t high, low; int32_t e; } const table[6] = {
		{ 0x8000000000000000, 0, 0 }, { 0xd49a784bcd1b8afe, 0x492bf6ff4dafdb4c, 1 }, { 0xb8aa3b295c17f0bb, 0xbe87fed0691d3e88, 0 },
		{ 0xc90fdaa22168c234, 0xc4c6628b80dc1cd1, 1 }, { 0x9a209a84fbcff798, 0x8f8959ac0b7c9178, -2 }, { 0xb17217f7d1cf79ab, 0xc9e3b39803f2f6af, -1 },
	};
	struct X87Real r = { 0, 0 };
	if (n < 6) {
		uint64_t const m = x87Drop_(table[n].high, table[n].low, 0, false);
		r = x87Pack_(false, table[n].e, m);
		x87Now_.up = false;              // (it isn't said)
	}
	x87Push_(r);
	return n == 0 || n == 6 ? 4 : 8;
}
static void x87Examine_(void) {
	static uint16_t const codes[] = { [X87_ZERO] = X87_C3, [X87_FINITE] = X87_C2, [X87_INFINITE] = X87_C2 | X87_C0, [X87_QUIET] = X87_C0,
		[X87_SIGNALING] = X87_C0, [X87_UNSUPPORTED] = 0 };
	struct X87Number const a = x87At_(0);
	x87Codes_(X87_C3 | X87_C2 | X87_C0, (!x87Has_(0) ? X87_C3 | X87_C0 : a.small ? X87_C3 | X87_C2 : codes[a.kind]) | (a.minus ? X87_C1 : 0));
}
static void x87TakeApart_(void) {
	struct X87Real exponent = x87Indefinite_, rest = x87Indefinite_;
	if (x87Needs_(0)) {
		if (x87Has_(7)) {
			x87Now_.met |= X87_I | X87_SF;
			x87Now_.up = true;
		} else {
			struct X87Number const a = x87At_(0);
			if (x87Odd_(&a)) {
				exponent = rest = x87Nan_(&a);
			} else if (a.kind == X87_ZERO) {
				x87Now_.met |= X87_Z;
				exponent = x87Infinity_(true);
				rest = x87Zero_(a.minus);
			} else if (a.kind == X87_INFINITE) {
				exponent = x87Infinity_(false);
				rest = x87Infinity_(a.minus);
			} else {
				x87Now_.met |= a.small ? X87_D : 0;
				exponent = x87Load_(x87OpenInteger_(a.e));
				rest = x87Pack_(a.minus, 0, a.m);
			}
		}
	}
	if (x87Give_(0, exponent)) {
		x87Turn_(7);
		x87Set_(0, rest);
	}
}
static void x87Trigonometry_(enum X87Turned what) {
	struct X87Real top = x87Indefinite_, then = x87Indefinite_;
	bool two = what >= X87_TANGENT;
	x87Codes_(X87_C2, 0);
	if (x87Needs_(0)) {
		if (two && x87Has_(7)) {
			x87Now_.met |= X87_I | X87_SF;
			x87Now_.up = true;
		} else {
			two = x87Turned_(what, x87At_(0), &top, &then);
		}
	}
	if (x87Give_(0, top) && two) {
		x87Turn_(7);
		x87Set_(0, then);
	}
}
static void x87Initialize_(void) {
	x86.fpu.control = 0x37f;
	x86.fpu.status = x86.fpu.opcode = 0;
	x86.fpu.used = x86.fpu.ignored = 0;
	x86.fpu.ip = x86.fpu.data = x86.fpu.cs = x86.fpu.ds = 0;
}
// A division's or root's clocks by the precision asked for
static inline unsigned x87Quicker_(void) { unsigned const bits = x87Bits_(); return bits == 24 ? 36 : bits == 53 ? 11 : 0; }
static inline unsigned x87OperateTime_(unsigned op) { return op == 1 ? 16 : op >= 6 ? 73 - x87Quicker_() : 10; }

static unsigned x87Alone_(unsigned byte) {
	switch (byte) {
	case 0xd0: return 3;
	case 0xe0: case 0xe1: {
		struct X87Real r = x87Get_(0);
		r.se = byte & 1 ? r.se & 0x7fff : r.se ^ 0x8000;
		x87Give_(0, x87Needs_(0) ? r : x87Indefinite_);
		return byte & 1 ? 3 : 6;
	}
	case 0xe4: x87CompareWith_(x87Needs_(0), (struct X87Number) { .kind = X87_ZERO }, false, 0); return 4;
	case 0xe5: x87Examine_(); return 8;
	case 0xe8 ... 0xee: return x87Constant_(byte & 7);
	case 0xf0: x87Give_(0, x87Needs_(0) ? x87Power2_(x87At_(0)) : x87Indefinite_); return 242;
	case 0xf1: case 0xf3: case 0xf9: {
		struct X87Real r = x87Indefinite_;
		if (x87NeedsBoth_(1)) {
			struct X87Number const x = x87At_(0), y = x87At_(1);
			r = byte == 0xf3 ? x87Arctangent_(y, x) : x87LogarithmOf_(y, x, byte == 0xf9);
		}
		if (x87Give_(1, r)) {
			x87Pop_();
		}
		return byte == 0xf3 ? 289 : byte == 0xf1 ? 311 : 313;
	}
	case 0xf2: x87Trigonometry_(X87_TANGENT); return 244;
	case 0xf4: x87TakeApart_(); return 19;
	case 0xf5: case 0xf8:
		x87Codes_(X87_C2, 0);
		x87Give_(0, x87NeedsBoth_(1) ? x87Remainder_(x87At_(0), x87At_(1), byte == 0xf5) : x87Indefinite_);
		return byte == 0xf5 ? 95 : 84;
	case 0xf6: x87Turn_(7); return 3;
	case 0xf7: x87Turn_(1); return 3;
	case 0xfa: x87Give_(0, x87Needs_(0) ? x87Root_(x87At_(0)) : x87Indefinite_); return 86;
	case 0xfb: x87Trigonometry_(X87_BOTH); return 291;
	case 0xfc: x87Give_(0, x87Needs_(0) ? x87RoundWhole_(x87At_(0)) : x87Indefinite_); return 29;
	case 0xfd: x87Give_(0, x87NeedsBoth_(1) ? x87Scale_(x87At_(0), x87At_(1)) : x87Indefinite_); return 31;
	case 0xfe: x87Trigonometry_(X87_SINE); return 241;
	case 0xff: x87Trigonometry_(X87_COSINE); return 241;
	default: return 0;
	}
}
static unsigned x87Registers_(unsigned op, unsigned byte) {
	unsigned const n = byte & 7, middle = byte >> 3 & 7;
	if ((op == 0 || op == 4 || op == 6) && (middle & 6) != 2) {
		bool const both = x87NeedsBoth_(n);
		bool const goes = x87Give_(op ? n : 0, both ? x87Operate_(middle, x87At_(0), x87At_(n)) : x87Indefinite_);
		if (op == 6 && goes) {
			x87Pop_();
		}
		return x87OperateTime_(middle);
	}
	switch (op << 3 | middle) {
	case 002: case 003: x87CompareWith_(x87NeedsBoth_(n), x87At_(n), false, middle & 1); return 4;
	case 010: x87Push_(x87Needs_(n) ? x87Get_(n) : x87Indefinite_); return 4;
	case 011: {
		bool const both = x87NeedsBoth_(n);
		struct X87Real const a = x87Has_(0) ? x87Get_(0) : x87Indefinite_, b = x87Has_(n) ? x87Get_(n) : x87Indefinite_;
		if (both || x87Goes_()) {
			x87Set_(n, a);
			x87Set_(0, b);
		}
		return 4;
	}
	case 012: case 014 ... 017: return x87Alone_(byte);
	case 025: x87CompareWith_(x87NeedsBoth_(1), x87At_(1), true, 2); return 5;
	case 063: x87CompareWith_(x87NeedsBoth_(1), x87At_(1), false, 2); return 5;
	case 050: x86.fpu.used &= (uint8_t) ~(1u << x87Place_(n)); return 3;
	case 052: case 053:
		if (x87Give_(n, x87Needs_(0) ? x87Get_(0) : x87Indefinite_) && middle & 1) {
			x87Pop_();
		}
		return 3;
	case 054: case 055: x87CompareWith_(x87NeedsBoth_(n), x87At_(n), true, middle & 1); return 4;
	default: return 0;
	}
}

// Whether there is no such instruction without memory
static bool x87Undefined_(unsigned op, unsigned byte) {
	unsigned const middle = byte >> 3 & 7;
	switch (op) {
	case 0: return false;
	case 1: return middle == 3 || (middle == 2 && byte != 0xd0) || byte == 0xe2 || byte == 0xe3 || byte == 0xe6 || byte == 0xe7 || byte == 0xef;
	case 2: return byte != 0xe9;
	case 3: return byte < 0xe0 || byte > 0xe4;
	case 4: return (middle & 6) == 2;
	case 5: return middle == 1 || middle > 5;
	case 6: return middle == 2 || (middle == 3 && byte != 0xd9);
	default: return byte != 0xe0;
	}
}

// --- The shortest way for ordinary numbers

// For the recompiler, and the same to the bit as what is above: numbers that are neither denormal nor more than finite, rounded to the nearest
// or chopped, and P's exception masked. Each is the status word's C1 and P, or X87_LONG for what has to be done the long way
#define X87_LONG 0xffffffffu
static inline bool x87QuickMode_(void) {
	unsigned const way = x86.fpu.control >> 10 & 3;
	return x86.fpu.control & X87_P && (way == X87_NEAREST || way == X87_CHOP);
}
static inline bool x87Ordinary_(struct X87Real a) { return (a.se & 0x7fffu) - 1 < 0x7ffe && a.m >> 63; }
static inline void x87QuickEnd_(uint32_t seen) { x86.fpu.status = (uint16_t) ((x86.fpu.status & ~X87_C1) | seen); }
// high and low, whose first bit is there, to so many bits; e goes up when they were all ones
static inline uint64_t x87QuickRound_(uint64_t high, uint64_t low, unsigned bits, int32_t* e, uint32_t* seen) {
	unsigned const spare = 64 - bits;
	uint64_t const half = spare ? high >> (spare - 1) & 1 : low >> 63, rest = spare ? high << (65 - spare) | low : low << 1;
	bool const up = !(x86.fpu.control >> 10 & 3) && half && (rest || high >> spare & 1);
	uint64_t m = (high >> spare << spare) + ((uint64_t) up << spare);
	if (__builtin_expect(!m, 0)) {
		m = (uint64_t) 1 << 63;
		++*e;
	}
	*seen = (half || rest ? X87_P : 0) | (up ? X87_C1 : 0);
	return m;
}
// ADD, MUL, SUB and SUBR, by their numbers
static inline uint32_t x87QuickOperate_(unsigned op, struct X87Real a, struct X87Real b, struct X87Real* to) {
	if (!x87Ordinary_(a) || !x87Ordinary_(b)) {
		return X87_LONG;
	}
	int32_t e;
	unsigned sign;
	X87Wide_ all;
	if (op == 1) {
		all = x87Product_(a.m, b.m);
		unsigned const lost = !(all.high >> 63);
		all = x87Left_(all, lost);
		sign = (a.se ^ b.se) & 0x8000;
		e = (a.se & 0x7fff) + (b.se & 0x7fff) - X87_MOST + 1 - (int32_t) lost;
	} else {
		b.se ^= op == 4 ? 0x8000 : 0;
		a.se ^= op == 5 ? 0x8000 : 0;
		if ((a.se & 0x7fff) < (b.se & 0x7fff) || ((a.se & 0x7fff) == (b.se & 0x7fff) && a.m < b.m)) {
			struct X87Real const other = a;
			a = b;
			b = other;
		}
		unsigned const apart = (a.se & 0x7fffu) - (b.se & 0x7fffu);
		if (apart > 126) {
			return X87_LONG;
		}
		X87Wide_ const large = { a.m >> 1, a.m << 63 }, whole = { b.m >> 1, b.m << 63 };
		X87Wide_ little = x87Right_(whole, apart);
		little.low |= apart && x87Any_(x87Left_(whole, 128 - apart));
		all = (a.se ^ b.se) & 0x8000 ? x87Minus_(large, little) : x87Plus_(large, little);
		if (!x87Any_(all)) {
			return X87_LONG;
		}
		int const lost = all.high ? __builtin_clzll(all.high) : 64 + __builtin_clzll(all.low);
		all = x87Left_(all, (unsigned) lost);
		sign = a.se & 0x8000;
		e = (a.se & 0x7fff) + 1 - lost;
	}
	uint32_t seen;
	uint64_t const m = x87QuickRound_(all.high, all.low, x87Bits_(), &e, &seen);
	if (e < 1 || e > 0x7ffe) {
		return X87_LONG;
	}
	*to = (struct X87Real) { m, (uint16_t) (sign | (unsigned) e) };
	return seen;
}
// From memory's 32 or 64 bits: false when it has to be the long way
static inline bool x87QuickOpen_(uint64_t data, bool twice, struct X87Real* to) {
	unsigned const field = twice ? data >> 52 & 0x7ff : (uint32_t) data >> 23 & 0xff, sign = twice ? data >> 48 & 0x8000 : (uint32_t) data >> 16 & 0x8000;
	uint64_t const fraction = twice ? data << 12 : data << 41;
	if (field - 1 >= (twice ? 0x7feu : 0xfeu)) {
		*to = (struct X87Real) { 0, (uint16_t) sign };
		return !field && !fraction;
	}
	*to = (struct X87Real) { fraction >> 1 | (uint64_t) 1 << 63, (uint16_t) (sign | (field + (twice ? X87_MOST - 1023 : X87_MOST - 127))) };
	return true;
}
// To memory's
static inline uint32_t x87QuickShort_(struct X87Real a, bool twice, uint64_t* data) {
	uint64_t const sign = a.se >> 15;
	int32_t e = (a.se & 0x7fff) - (twice ? X87_MOST - 1023 : X87_MOST - 127);
	uint32_t seen = 0;
	uint64_t m = a.m;
	if (!m && !(a.se & 0x7fff)) {
		e = 0;
	} else if (!x87Ordinary_(a)) {
		return X87_LONG;
	} else {
		m = x87QuickRound_(m, 0, twice ? 53 : 24, &e, &seen);
		if (e < 1 || e > (twice ? 0x7fe : 0xfe)) {
			return X87_LONG;
		}
	}
	*data = twice ? sign << 63 | (uint64_t) (uint32_t) e << 52 | m << 1 >> 12 : sign << 31 | (uint64_t) (uint32_t) e << 23 | m << 1 >> 41;
	return seen;
}
// An instruction with registers, or X87_LONG with nothing done
static inline uint32_t x87QuickRegisters_(unsigned op, unsigned byte) {
	unsigned const n = byte & 7, middle = byte >> 3 & 7;
	if (!x87Has_(0) || !x87Has_(n)) {
		return X87_LONG;
	}
	struct X87Real const top = x87Get_(0), other = x87Get_(n);
	if ((op == 0 || op == 4 || op == 6) && middle < 6 && (middle & 6) != 2) {
		struct X87Real r;
		uint32_t const seen = x87QuickOperate_(middle, top, other, &r);
		if (seen != X87_LONG) {
			x87Set_(op ? n : 0, r);
			if (op == 6) {
				x87Pop_();
			}
		}
		return seen;
	}
	switch (op << 3 | middle) {
	case 010:
		if (x87Has_(7)) {
			return X87_LONG;
		}
		x87Turn_(7);
		x87Set_(0, other);
		return 0;
	case 011:
		x87Set_(n, top);
		x87Set_(0, other);
		return 0;
	case 052: case 053:
		x87Set_(n, top);
		if (middle & 1) {
			x87Pop_();
		}
		return 0;
	default: return X87_LONG;
	}
}
static inline unsigned x87QuickTime_(unsigned op, unsigned byte) {
	unsigned const middle = byte >> 3 & 7;
	return op == 1 ? 4 : op == 5 ? 3 : x87OperateTime_(middle);
}

static __attribute__((cold, unused)) void x87Loaded_(void) {
	x86.fpu.control = (x86.fpu.control & 0x1f3f) | 0x40;
	x86.fpu.opcode &= 0x7ff;
	x87Summary_();
}
