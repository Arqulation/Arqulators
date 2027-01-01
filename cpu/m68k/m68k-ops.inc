// Made by tools/m68kgen.py from ares's 68000 (component/processor/m68000); edit that, not this.

static inline __attribute__((always_inline)) void instructionABCD_EE(struct M68kEa* from, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionADD_ED(u32 Size, struct M68kEa* from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionADD_DE(u32 Size, struct M68kDr from, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionADDA_EA(u32 Size, struct M68kEa* from, struct M68kAr with);
static inline __attribute__((always_inline)) void instructionADDI_E(u32 Size, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionADDQ_IE(u32 Size, u32 immediate, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionADDQ_IA(u32 Size, u32 immediate, struct M68kAr with);
static inline __attribute__((always_inline)) void instructionADDX_EE(u32 Size, struct M68kEa* from, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionAND_ED(u32 Size, struct M68kEa* from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionAND_DE(u32 Size, struct M68kDr from, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionANDI_E(u32 Size, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionANDI_TO_CCR(void);
static inline __attribute__((always_inline)) void instructionANDI_TO_SR(void);
static inline __attribute__((always_inline)) void instructionASL_ID(u32 Size, u32 count, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionASL_DD(u32 Size, struct M68kDr from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionASL_E(struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionASR_ID(u32 Size, u32 count, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionASR_DD(u32 Size, struct M68kDr from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionASR_E(struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionBCC_II(u32 test, u32 displacement);
static inline __attribute__((always_inline)) void instructionBCHG_DE(u32 Size, struct M68kDr bit, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionBCHG_E(u32 Size, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionBCLR_DE(u32 Size, struct M68kDr bit, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionBCLR_E(u32 Size, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionBRA_I(u32 displacement);
static inline __attribute__((always_inline)) void instructionBSET_DE(u32 Size, struct M68kDr bit, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionBSET_E(u32 Size, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionBSR_I(u32 displacement);
static inline __attribute__((always_inline)) void instructionBTST_DE(u32 Size, struct M68kDr bit, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionBTST_E(u32 Size, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionCHK_DE(struct M68kDr compare, struct M68kEa* maximum);
static inline __attribute__((always_inline)) void instructionCLR_E(u32 Size, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionCMP_ED(u32 Size, struct M68kEa* from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionCMPA_EA(u32 Size, struct M68kEa* from, struct M68kAr with);
static inline __attribute__((always_inline)) void instructionCMPI_E(u32 Size, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionCMPM_EE(u32 Size, struct M68kEa* from, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionDBCC_ID(u32 test, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionDIVS_ED(struct M68kEa* from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionDIVU_ED(struct M68kEa* from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionEOR_DE(u32 Size, struct M68kDr from, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionEORI_E(u32 Size, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionEORI_TO_CCR(void);
static inline __attribute__((always_inline)) void instructionEORI_TO_SR(void);
static inline __attribute__((always_inline)) void instructionEXG_DD(struct M68kDr x, struct M68kDr y);
static inline __attribute__((always_inline)) void instructionEXG_AA(struct M68kAr x, struct M68kAr y);
static inline __attribute__((always_inline)) void instructionEXG_DA(struct M68kDr x, struct M68kAr y);
static inline __attribute__((always_inline)) void instructionEXT_D_Word(struct M68kDr with);
static inline __attribute__((always_inline)) void instructionEXT_D_Long(struct M68kDr with);
static inline __attribute__((always_inline)) void instructionILLEGAL_I(u32 code);
static inline __attribute__((always_inline)) void instructionJMP_E(struct M68kEa* from);
static inline __attribute__((always_inline)) void instructionJSR_E(struct M68kEa* from);
static inline __attribute__((always_inline)) void instructionLEA_EA(struct M68kEa* from, struct M68kAr to);
static inline __attribute__((always_inline)) void instructionLINK_A(struct M68kAr with);
static inline __attribute__((always_inline)) void instructionLSL_ID(u32 Size, u32 count, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionLSL_DD(u32 Size, struct M68kDr from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionLSL_E(struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionLSR_ID(u32 Size, u32 count, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionLSR_DD(u32 Size, struct M68kDr from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionLSR_E(struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionMOVE_EE(u32 Size, struct M68kEa* from, struct M68kEa* to);
static inline __attribute__((always_inline)) void instructionMOVEA_EA(u32 Size, struct M68kEa* from, struct M68kAr to);
static inline __attribute__((always_inline)) void instructionMOVEM_TO_MEM_E(u32 Size, struct M68kEa* to);
static inline __attribute__((always_inline)) void instructionMOVEM_TO_REG_E(u32 Size, struct M68kEa* from);
static inline __attribute__((always_inline)) void instructionMOVEP_DE(u32 Size, struct M68kDr from, struct M68kEa* to);
static inline __attribute__((always_inline)) void instructionMOVEP_ED(u32 Size, struct M68kEa* from, struct M68kDr to);
static inline __attribute__((always_inline)) void instructionMOVEQ_ID(u32 immediate, struct M68kDr to);
static inline __attribute__((always_inline)) void instructionMOVE_FROM_SR_E(struct M68kEa* to);
static inline __attribute__((always_inline)) void instructionMOVE_TO_CCR_E(struct M68kEa* from);
static inline __attribute__((always_inline)) void instructionMOVE_TO_SR_E(struct M68kEa* from);
static inline __attribute__((always_inline)) void instructionMOVE_FROM_USP_A(struct M68kAr to);
static inline __attribute__((always_inline)) void instructionMOVE_TO_USP_A(struct M68kAr from);
static inline __attribute__((always_inline)) void instructionMULS_ED(struct M68kEa* from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionMULU_ED(struct M68kEa* from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionNBCD_E(struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionNEG_E(u32 Size, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionNEGX_E(u32 Size, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionNOP(void);
static inline __attribute__((always_inline)) void instructionNOT_E(u32 Size, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionOR_ED(u32 Size, struct M68kEa* from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionOR_DE(u32 Size, struct M68kDr from, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionORI_E(u32 Size, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionORI_TO_CCR(void);
static inline __attribute__((always_inline)) void instructionORI_TO_SR(void);
static inline __attribute__((always_inline)) void instructionPEA_E(struct M68kEa* from);
static inline __attribute__((always_inline)) void instructionRESET(void);
static inline __attribute__((always_inline)) void instructionROL_ID(u32 Size, u32 count, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionROL_DD(u32 Size, struct M68kDr from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionROL_E(struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionROR_ID(u32 Size, u32 count, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionROR_DD(u32 Size, struct M68kDr from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionROR_E(struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionROXL_ID(u32 Size, u32 count, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionROXL_DD(u32 Size, struct M68kDr from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionROXL_E(struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionROXR_ID(u32 Size, u32 count, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionROXR_DD(u32 Size, struct M68kDr from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionROXR_E(struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionRTE(void);
static inline __attribute__((always_inline)) void instructionRTR(void);
static inline __attribute__((always_inline)) void instructionRTS(void);
static inline __attribute__((always_inline)) void instructionSBCD_EE(struct M68kEa* from, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionSCC_IE(u32 test, struct M68kEa* to);
static inline __attribute__((always_inline)) void instructionSTOP(void);
static inline __attribute__((always_inline)) void instructionSUB_ED(u32 Size, struct M68kEa* from, struct M68kDr with);
static inline __attribute__((always_inline)) void instructionSUB_DE(u32 Size, struct M68kDr from, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionSUBA_EA(u32 Size, struct M68kEa* from, struct M68kAr to);
static inline __attribute__((always_inline)) void instructionSUBI_E(u32 Size, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionSUBQ_IE(u32 Size, u32 immediate, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionSUBQ_IA(u32 Size, u32 immediate, struct M68kAr with);
static inline __attribute__((always_inline)) void instructionSUBX_EE(u32 Size, struct M68kEa* from, struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionSWAP_D(struct M68kDr with);
static inline __attribute__((always_inline)) void instructionTAS_E(struct M68kEa* with);
static inline __attribute__((always_inline)) void instructionTRAP_I(u32 vector);
static inline __attribute__((always_inline)) void instructionTRAPV(void);
static inline __attribute__((always_inline)) void instructionTST_E(u32 Size, struct M68kEa* from);
static inline __attribute__((always_inline)) void instructionUNLK_A(struct M68kAr with);
static inline __attribute__((always_inline)) void instructionEXT_D(u32 Size, struct M68kDr with);

static inline __attribute__((always_inline)) void instructionABCD_EE(struct M68kEa* from, struct M68kEa* with) {
  auto source = m_read(Byte, 0, 0, from);
  if(with->mode == AddressRegisterIndirectWithPreDecrement) m_looks(0);
  auto target = m_read(Byte, Hold, Fast, with);
  auto result = source + target + m68k.r.x;
  bool c = false;
  bool v = false;

  if(((target ^ source ^ result) & 0x10) || (result & 0x0f) >= 0x0a) {
    auto previous = result;
    result += 0x06;
    v |= ((~previous & 0x80) & (result & 0x80));
  }

  if(result >= 0xa0) {
    auto previous = result;
    result += 0x60;
    c  = true;
    v |= ((~previous & 0x80) & (result & 0x80));
  }

  m_prefetch();
  m_write(Byte, 0, with, result);
  if(with->mode == DataRegisterDirect) m_idle(2);

  m68k.r.c = c;
  m68k.r.v = v;
  m68k.r.z = m_clip(Byte, result) ? 0 : m68k.r.z;
  m68k.r.n = m_sign(Byte, result) < 0;
  m68k.r.x = m68k.r.c;
}

static inline __attribute__((always_inline)) void instructionADD_ED(u32 Size, struct M68kEa* from, struct M68kDr with) {
  auto source = m_read(Size, 0, 0, from);
  auto target = m_read(Size, 0, 0, with);
  auto result = m_ADD(Size, 0, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
  if(Size == Long) {
    if(from->mode == DataRegisterDirect || from->mode == AddressRegisterDirect || from->mode == Immediate) {
      m_idle(4);
    } else {
      m_idle(2);
    }
  }
}

static inline __attribute__((always_inline)) void instructionADD_DE(u32 Size, struct M68kDr from, struct M68kEa* with) {
  auto source = m_read(Size, 0, 0, from);
  auto target = m_read(Size, Hold, 0, with);
  auto result = m_ADD(Size, 0, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionADDA_EA(u32 Size, struct M68kEa* from, struct M68kAr with) {
  auto source = m_sign(Size, m_read(Size, 0, 0, from));
  auto target = m_read(Long, 0, 0, with);
  m_prefetch();
  m_write(Long, 0, with, source + target);
  if(Size != Long || from->mode == DataRegisterDirect || from->mode == AddressRegisterDirect || from->mode == Immediate) {
    m_idle(4);
  } else {
    m_idle(2);
  }
}

static inline __attribute__((always_inline)) void instructionADDI_E(u32 Size, struct M68kEa* with) {
  auto source = m_extension(Size);
  auto target = m_read(Size, Hold, 0, with);
  auto result = m_ADD(Size, 0, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(4);
  }
}

static inline __attribute__((always_inline)) void instructionADDQ_IE(u32 Size, u32 immediate, struct M68kEa* with) {
  auto source = immediate;
  auto target = m_read(Size, Hold, 0, with);
  auto result = m_ADD(Size, 0, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(4);
  }
}

static inline __attribute__((always_inline)) void instructionADDQ_IA(u32 Size, u32 immediate, struct M68kAr with) {
  auto result = m_read(Long, 0, 0, with) + immediate;
  m_prefetch();
  m_write(Long, 0, with, result);
  m_idle(4);
}

static inline __attribute__((always_inline)) void instructionADDX_EE(u32 Size, struct M68kEa* from, struct M68kEa* with) {
  auto source = m_read(Size, 0, 0, from);
  if(Size != Long && with->mode == AddressRegisterIndirectWithPreDecrement) m_looks(0);
  auto target = m_read(Size, Hold, Fast, with);
  auto result = m_ADD(Size, Extend, source, target);
  if(Size == Long) {
    if(with->mode == AddressRegisterIndirectWithPreDecrement) {
      m_looks(0);
      m_write(Word, 0, with, result >>  0);
      m_prefetch();
      m_write(Word, 0, with, result >>  16);
    } else {
      m_prefetch();
      m_write(Long, 0, with, result);
      m_idle(4);
    }
  } else {
    m_prefetch();
    m_write(Size, 0, with, result);
  }
}

static inline __attribute__((always_inline)) void instructionAND_ED(u32 Size, struct M68kEa* from, struct M68kDr with) {
  auto source = m_read(Size, 0, 0, from);
  auto target = m_read(Size, 0, 0, with);
  auto result = m_AND(Size, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
  if(Size == Long) {
    if(from->mode == DataRegisterDirect || from->mode == Immediate) {
      m_idle(4);
    } else {
      m_idle(2);
    }
  }
}

static inline __attribute__((always_inline)) void instructionAND_DE(u32 Size, struct M68kDr from, struct M68kEa* with) {
  auto source = m_read(Size, 0, 0, from);
  auto target = m_read(Size, Hold, 0, with);
  auto result = m_AND(Size, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionANDI_E(u32 Size, struct M68kEa* with) {
  auto source = m_extension(Size);
  auto target = m_read(Size, Hold, 0, with);
  auto result = m_AND(Size, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
  if(Size == Long) {
    //note: m68000um.pdf erroneously lists ANDI.L #,Dn as 14(3/0), but is in fact 16(3/0)
    if(with->mode == DataRegisterDirect) m_idle(4);
  }
}

static inline __attribute__((always_inline)) void instructionANDI_TO_CCR(void) {
  auto data = m_extension(Word);
  m_writeCCR(m_readCCR() & data);
  m_idle(8);
  m_read(Word, 0, 0, m68k.r.pc);
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionANDI_TO_SR(void) {
  if(m_supervisor()) {
    auto data = m_extension(Word);
    m_writeSR(m_readSR() & data);
    m_idle(8);
    m_read(Word, 0, 0, m68k.r.pc);
    m_prefetch();
  }
}

static inline __attribute__((always_inline)) void instructionASL_ID(u32 Size, u32 count, struct M68kDr with) {
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_ASL(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionASL_DD(u32 Size, struct M68kDr from, struct M68kDr with) {
  auto count = m_read(Long, 0, 0, from) & 63;
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_ASL(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionASL_E(struct M68kEa* with) {
  auto result = m_ASL(Word, m_read(Word, Hold, 0, with), 1);
  m_prefetch();
  m_write(Word, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionASR_ID(u32 Size, u32 count, struct M68kDr with) {
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_ASR(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionASR_DD(u32 Size, struct M68kDr from, struct M68kDr with) {
  auto count = m_read(Long, 0, 0, from) & 63;
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_ASR(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionASR_E(struct M68kEa* with) {
  auto result = m_ASR(Word, m_read(Word, Hold, 0, with), 1);
  m_prefetch();
  m_write(Word, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionBCC_II(u32 test, u32 displacement) {
  if(!m_condition(test)) {
    m_idle(4);
    if(!displacement) m_prefetch();
  } else {
    m_idle(2);
    auto offset = displacement ? (s8)displacement : (s16)m_prefetched() - 2;
    m68k.r.pc -= 2;
    m68k.r.pc += offset;
    m_prefetch();
  }
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionBCHG_DE(u32 Size, struct M68kDr bit, struct M68kEa* with) {
  auto index = m_read(Size, 0, 0, bit) & m_bits(Size) - 1;
  auto test = m_read(Size, Hold, 0, with);
  m68k.r.z = ((test) >> (index) & 1) == 0;
  test ^= 1u << (index);
  m_prefetch();
  m_write(Size, 0, with, test);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(index < 16 ? 2 : 4);
  }
}

static inline __attribute__((always_inline)) void instructionBCHG_E(u32 Size, struct M68kEa* with) {
  auto index = m_extension(Word) & m_bits(Size) - 1;
  auto test = m_read(Size, Hold, 0, with);
  m68k.r.z = ((test) >> (index) & 1) == 0;
  test ^= 1u << (index);
  m_prefetch();
  m_write(Size, 0, with, test);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(index < 16 ? 2 : 4);
  }
}

static inline __attribute__((always_inline)) void instructionBCLR_DE(u32 Size, struct M68kDr bit, struct M68kEa* with) {
  auto index = m_read(Size, 0, 0, bit) & m_bits(Size) - 1;
  auto test = m_read(Size, Hold, 0, with);
  m68k.r.z = ((test) >> (index) & 1) == 0;
  test &= ~(1u << (index));
  m_prefetch();
  m_write(Size, 0, with, test);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(index < 16 ? 4 : 6);
  }
}

static inline __attribute__((always_inline)) void instructionBCLR_E(u32 Size, struct M68kEa* with) {
  auto index = m_extension(Word) & m_bits(Size) - 1;
  auto test = m_read(Size, Hold, 0, with);
  m68k.r.z = ((test) >> (index) & 1) == 0;
  test &= ~(1u << (index));
  m_prefetch();
  m_write(Size, 0, with, test);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(index < 16 ? 4 : 6);
  }
}

static inline __attribute__((always_inline)) void instructionBRA_I(u32 displacement) {
  m_idle(2);
  auto offset = displacement ? (s8)displacement : (s16)m_prefetched() - 2;
  m68k.r.pc -= 2;
  m68k.r.pc += offset;
  m_prefetch();
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionBSET_DE(u32 Size, struct M68kDr bit, struct M68kEa* with) {
  auto index = m_read(Size, 0, 0, bit) & m_bits(Size) - 1;
  auto test = m_read(Size, Hold, 0, with);
  m68k.r.z = ((test) >> (index) & 1) == 0;
  test |= 1u << (index);
  m_prefetch();
  m_write(Size, 0, with, test);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(index < 16 ? 2 : 4);
  }
}

static inline __attribute__((always_inline)) void instructionBSET_E(u32 Size, struct M68kEa* with) {
  auto index = m_extension(Word) & m_bits(Size) - 1;
  auto test = m_read(Size, Hold, 0, with);
  m68k.r.z = ((test) >> (index) & 1) == 0;
  test |= 1u << (index);
  m_prefetch();
  m_write(Size, 0, with, test);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(index < 16 ? 2 : 4);
  }
}

static inline __attribute__((always_inline)) void instructionBSR_I(u32 displacement) {
  m_idle(2);
  auto offset = displacement ? (s8)displacement : (s16)m_prefetched() - 2;
  m68k.r.pc -= 2;
  m_push(Long, m68k.r.pc);
  m68k.r.pc += offset;
  m_prefetch();
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionBTST_DE(u32 Size, struct M68kDr bit, struct M68kEa* with) {
  auto index = m_read(Size, 0, 0, bit) & m_bits(Size) - 1;
  auto test = m_read(Size, 0, 0, with);
  m68k.r.z = ((test) >> (index) & 1) == 0;
  m_prefetch();
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(2);
  }
  if(Size == Byte) {
    if(with->mode == Immediate) m_idle(2);
  }
}

static inline __attribute__((always_inline)) void instructionBTST_E(u32 Size, struct M68kEa* with) {
  auto index = m_extension(Word) & m_bits(Size) - 1;
  auto test = m_read(Size, 0, 0, with);
  m68k.r.z = ((test) >> (index) & 1) == 0;
  m_prefetch();
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(2);
  }
}

static inline __attribute__((always_inline)) void instructionCHK_DE(struct M68kDr compare, struct M68kEa* maximum) {
  auto source = m_read(Word, 0, 0, compare);
  auto target = m_read(Word, 0, 0, maximum);
  m_CMP(Word, source, target);
  m_idle(2);
  bool bound = m68k.r.n || m68k.r.v;
  m_CMP(Word, 0, source);
  m_idle(2);

  if(bound) {
    m_prefetched();
    return m_exception(Exception_BoundsCheck, Vector_BoundsCheck, 0);
  }

  m_idle(2);

  if(m68k.r.n) {
    m_prefetched();
    return m_exception(Exception_BoundsCheck, Vector_BoundsCheck, 0);
  }

  m_looks(2);
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionCLR_E(u32 Size, struct M68kEa* with) {
  m_read(Size, Hold, 0, with);
  m_prefetch();
  m_write(Size, 0, with, 0);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect || with->mode == AddressRegisterDirect) m_idle(2);
  }
  m68k.r.c = 0;
  m68k.r.v = 0;
  m68k.r.z = 1;
  m68k.r.n = 0;
}

static inline __attribute__((always_inline)) void instructionCMP_ED(u32 Size, struct M68kEa* from, struct M68kDr with) {
  auto source = m_read(Size, 0, 0, from);
  auto target = m_read(Size, 0, 0, with);
  m_CMP(Size, source, target);
  m_prefetch();
  if(Size == Long) m_idle(2);
}

static inline __attribute__((always_inline)) void instructionCMPA_EA(u32 Size, struct M68kEa* from, struct M68kAr with) {
  auto source = m_sign(Size, m_read(Size, 0, 0, from));
  auto target = m_read(Long, 0, 0, with);
  m_CMP(Long, source, target);
  m_prefetch();
  m_idle(2);
}

static inline __attribute__((always_inline)) void instructionCMPI_E(u32 Size, struct M68kEa* with) {
  auto source = m_extension(Size);
  auto target = m_read(Size, 0, 0, with);
  m_CMP(Size, source, target);
  m_prefetch();
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(2);
  }
}

static inline __attribute__((always_inline)) void instructionCMPM_EE(u32 Size, struct M68kEa* from, struct M68kEa* with) {
  auto source = m_read(Size, 0, 0, from);
  m_looks(0);
  auto target = m_read(Size, 0, 0, with);
  m_CMP(Size, source, target);
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionDBCC_ID(u32 test, struct M68kDr with) {
  m_idle(2);
  m68k.r.pc -= 2;
  if(!m_condition(test)) { // cc false
    auto disp = m_sign(Word, m68k.r.irc);
    // predict branch
    m68k.r.pc += disp;
    m_prefetch();
    // decrement register
    u16 result = m_read(Word, 0, 0, with);
    m_write(Word, 0, with, result - 1);
    if(result) {
      // branch taken
      m_prefetch(); 
      return;
    } else {
      // branch not taken
      m68k.r.pc -= disp;
    }
  } else { // cc true
    m_idle(2);
    m68k.r.pc += 2;
  }
  m_prefetch();
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionDIVS_ED(struct M68kEa* from, struct M68kDr with) {
  u32 dividend = m_read(Long, 0, 0, with), odividend = dividend;
  u32 divisor  = m_read(Word, 0, 0, from) << 16, odivisor = divisor;

  if(divisor == 0) {
    m_idle(4);
    m_prefetched();
    return m_exception(Exception_DivisionByZero, Vector_DivisionByZero, 0);
  }

  if(divisor >> 31) {
    divisor = -divisor;
  }

  if(dividend >> 31) {
    dividend = -dividend;
    m_idle(2);
  }

  m68k.r.c = 0;
  if(m68k.r.v = dividend >= divisor) {
    m68k.r.z = 0;
    m68k.r.n = 1;
    m_idle(12);
    m_looks(2);
    m_prefetch();
    return;
  }

  u16 quotient = 0;
  bool carry = 0;
  u32 ticks = 12+8;
  for(u32 index = 0; index < (15); ++index) {
    dividend = dividend << 1;
    quotient = quotient << 1 | carry;
    if(carry = dividend >= divisor) dividend -= divisor;
    ticks += !carry ? 8 : 6;
  }
  quotient = quotient << 1 | carry;
  dividend = dividend << 1;
  if(carry = dividend >= divisor) dividend -= divisor;
  quotient = quotient << 1 | carry;
  ticks += 4;

  if(odivisor >> 31) {
    ticks += 4;
    if(odividend >> 31) {
      if(quotient >> 15) m68k.r.v = 1;
      dividend = -dividend;
    } else {
      quotient = -quotient;
      if(quotient && !(quotient >> 15)) m68k.r.v = 1;
    }
  } else if(odividend >> 31) {
    ticks += 6;
    quotient = -quotient;
    if(quotient && !(quotient >> 15)) m68k.r.v = 1;
    dividend = -dividend;
  } else {
    ticks += 2;
    if(quotient >> 15) m68k.r.v = 1;
  }

  if(m68k.r.v) {
    m68k.r.z = 0;
    m68k.r.n = 1;
    m_idle(ticks);
    m_looks(2);
    m_prefetch();
    return;
  }

  m68k.r.z = m_clip(Word, quotient) == 0;
  m68k.r.n = m_sign(Word, quotient) < 0;

  m_idle(ticks);
  m_write(Long, 0, with, dividend | quotient);
  m_looks(2);
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionDIVU_ED(struct M68kEa* from, struct M68kDr with) {
  u32 dividend = m_read(Long, 0, 0, with);
  u32 divisor  = m_read(Word, 0, 0, from) << 16;

  if(divisor == 0) {
    m_idle(4);
    m_prefetched();
    return m_exception(Exception_DivisionByZero, Vector_DivisionByZero, 0);
  }

  m68k.r.c = 0;
  if(m68k.r.v = dividend >= divisor) {
    m68k.r.z = 0;
    m68k.r.n = 1;
    m_idle(6);
    m_looks(2);
    m_prefetch();
    return;
  }

  u32 ticks = 6;
  u16 quotient = 0;
  bool carry = 0;
  bool force = dividend >> 31;
  dividend = dividend << 1;
  for(u32 index = 0; index < (15); ++index) {
    if(carry = force || dividend >= divisor) dividend -= divisor;
    ticks += !carry ? 8 : !force ? 6 : 4;
    force = dividend >> 31;
    dividend = dividend << 1;
    quotient = quotient << 1 | carry;
  }

  if(carry = force || dividend >= divisor) dividend -= divisor;
  quotient = quotient << 1 | carry;
  m68k.r.z = m_clip(Word, quotient) == 0;
  m68k.r.n = m_sign(Word, quotient) < 0;

  m_idle(ticks+6);
  m_write(Long, 0, with, dividend | quotient);
  m_looks(2);
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionEOR_DE(u32 Size, struct M68kDr from, struct M68kEa* with) {
  auto source = m_read(Size, 0, 0, from);
  auto target = m_read(Size, Hold, 0, with);
  auto result = m_EOR(Size, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(4);
  }
}

static inline __attribute__((always_inline)) void instructionEORI_E(u32 Size, struct M68kEa* with) {
  auto source = m_extension(Size);
  auto target = m_read(Size, Hold, 0, with);
  auto result = m_EOR(Size, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(4);
  }
}

static inline __attribute__((always_inline)) void instructionEORI_TO_CCR(void) {
  auto data = m_extension(Word);
  m_writeCCR(m_readCCR() ^ data);
  m_idle(8);
  m_read(Word, 0, 0, m68k.r.pc);
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionEORI_TO_SR(void) {
  if(m_supervisor()) {
    auto data = m_extension(Word);
    m_writeSR(m_readSR() ^ data);
    m_idle(8);
    m_read(Word, 0, 0, m68k.r.pc);
    m_prefetch();
  }
}

static inline __attribute__((always_inline)) void instructionEXG_DD(struct M68kDr x, struct M68kDr y) {
  auto z = m_read(Long, 0, 0, x);
  m_write(Long, 0, x, m_read(Long, 0, 0, y));
  m_write(Long, 0, y, z);
  m_prefetch();
  m_idle(2);
}

static inline __attribute__((always_inline)) void instructionEXG_AA(struct M68kAr x, struct M68kAr y) {
  auto z = m_read(Long, 0, 0, x);
  m_prefetch();
  m_write(Long, 0, x, m_read(Long, 0, 0, y));
  m_write(Long, 0, y, z);
  m_idle(2);
}

static inline __attribute__((always_inline)) void instructionEXG_DA(struct M68kDr x, struct M68kAr y) {
  auto z = m_read(Long, 0, 0, x);
  m_prefetch();
  m_write(Long, 0, x, m_read(Long, 0, 0, y));
  m_write(Long, 0, y, z);
  m_idle(2);
}

static inline __attribute__((always_inline)) void instructionEXT_D_Word(struct M68kDr with) {
  auto result = (i8)m_read(Byte, 0, 0, with);
  m_prefetch();
  m_write(Word, 0, with, result);

  m68k.r.c = 0;
  m68k.r.v = 0;
  m68k.r.z = m_clip(Word, result) == 0;
  m68k.r.n = m_sign(Word, result) < 0;
}

static inline __attribute__((always_inline)) void instructionEXT_D_Long(struct M68kDr with) {
  auto result = (i16)m_read(Word, 0, 0, with);
  m_prefetch();
  m_write(Long, 0, with, result);

  m68k.r.c = 0;
  m68k.r.v = 0;
  m68k.r.z = m_clip(Long, result) == 0;
  m68k.r.n = m_sign(Long, result) < 0;
}

static inline __attribute__((always_inline)) void instructionILLEGAL_I(u32 code) {
  if(((code) >> 12 & 15) == 0xa) return m_exception(Exception_Illegal, Vector_IllegalLineA, 0);
  if(((code) >> 12 & 15) == 0xf) return m_exception(Exception_Illegal, Vector_IllegalLineF, 0);
  return m_exception(Exception_Illegal, Vector_IllegalInstruction, 0);
}

static inline __attribute__((always_inline)) void instructionJMP_E(struct M68kEa* from) {
  m68k.r.pc = m_prefetchedEa(from);
  m_prefetch();
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionJSR_E(struct M68kEa* from) {
  auto ir = m_prefetchedEa(from);
  auto pc = m68k.r.pc;
  m68k.r.pc = ir;
  m_prefetch();
  m_push(Long, pc - 2);
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionLEA_EA(struct M68kEa* from, struct M68kAr to) {
  m_write(Long, 0, to, m_fetch(Long, from));
  if(from->mode == AddressRegisterIndirectWithIndex || from->mode == ProgramCounterIndirectWithIndex) m_idle(2);
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionLINK_A(struct M68kAr with) {
  auto displacement = (i16)m_extension(Word);
  auto sp = ((struct M68kAr) { (7) & 7 });
  m_push(Long, m_read(Long, 0, 0, with));
  m_write(Long, 0, with, m_read(Long, 0, 0, sp));
  m_write(Long, 0, sp, m_read(Long, 0, 0, sp) + displacement);
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionLSL_ID(u32 Size, u32 count, struct M68kDr with) {
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_LSL(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionLSL_DD(u32 Size, struct M68kDr from, struct M68kDr with) {
  auto count = m_read(Long, 0, 0, from) & 63;
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_LSL(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionLSL_E(struct M68kEa* with) {
  auto result = m_LSL(Word, m_read(Word, Hold, 0, with), 1);
  m_prefetch();
  m_write(Word, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionLSR_ID(u32 Size, u32 count, struct M68kDr with) {
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_LSR(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionLSR_DD(u32 Size, struct M68kDr from, struct M68kDr with) {
  auto count = m_read(Long, 0, 0, from) & 63;
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_LSR(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionLSR_E(struct M68kEa* with) {
  auto result = m_LSR(Word, m_read(Word, Hold, 0, with), 1);
  m_prefetch();
  m_write(Word, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionMOVE_EE(u32 Size, struct M68kEa* from, struct M68kEa* to) {
  auto data = m_read(Size, 0, 0, from);
  m68k.r.c = 0;
  m68k.r.v = 0;
  m68k.r.z = m_clip(Size, data) == 0;
  m68k.r.n = m_sign(Size, data) < 0;

  if(to->mode == AddressRegisterIndirectWithPreDecrement) {
    m_prefetch();
    m_write(Size, 0, to, data);
  } else if(to->mode == AbsoluteLongIndirect && from->mode > AddressRegisterDirect && from->mode != Immediate) {
    // From memory, the write comes before the address's last word is replaced, so what it writes just ahead is run
    // (vAmigaTS's prefetch6 on an A500)
    u32 hi = m_prefetch();
    to->address = hi << 16 | m_prefetched();
    to->valid = true;
    m_write(Size, 0, to, data);
    m_refill();
    m_prefetch();
  } else {
    // Where interrupts are looked at, as an A500's 68000 was seen to (vAmigaTS's CPU/IPL)
    const bool memory = from->mode > AddressRegisterDirect && from->mode != Immediate;
    if(to->mode == AddressRegisterIndirectWithPostIncrement && Size != Long) {
      m_looks(0);
    } else if(Size == Long && (to->mode == AddressRegisterIndirectWithPostIncrement || (!memory && (to->mode ==
      AddressRegisterIndirect || to->mode == AddressRegisterIndirectWithDisplacement || to->mode == AddressRegisterIndirectWithIndex)))) {
      m_looksBetween();
    }
    m_write(Size, 0, to, data);
    m_prefetch();
  }
}

static inline __attribute__((always_inline)) void instructionMOVEA_EA(u32 Size, struct M68kEa* from, struct M68kAr to) {
  auto data = m_sign(Size, m_read(Size, 0, 0, from));
  m_write(Long, 0, to, data);
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionMOVEM_TO_MEM_E(u32 Size, struct M68kEa* to) {
  auto list = m_extension(Word);
  auto addr = m_fetch(Long, to);

  for(u32 n = 0; n < (16); ++n) {
    if(!((list) >> (n) & 1)) continue;
    //pre-decrement mode traverses registers in reverse order {A7-A0, D7-D0}
    u32 index = to->mode == AddressRegisterIndirectWithPreDecrement ? 15 - n : n;

    if(to->mode == AddressRegisterIndirectWithPreDecrement) addr -= m_bytes(Size);
    auto data = index < 8 ? m_read(Size, 0, 0, ((struct M68kDr) { (index) & 7 })) : m_read(Size, 0, 0, ((struct M68kAr) { (index) & 7 }));
    if(to->mode == AddressRegisterIndirectWithPreDecrement) {
        //pre-decrement mode writes longwords in reverse-word order (low word before high)
        m_write(Size, Reverse, addr, data);
    } else {
        m_write(Size, 0, addr, data);
    }
    if(to->mode != AddressRegisterIndirectWithPreDecrement) addr += m_bytes(Size);
  }

  struct M68kAr with = { (to->reg) & 7 };
  if(to->mode == AddressRegisterIndirectWithPreDecrement ) m_write(Long, 0, with, addr);
  if(to->mode == AddressRegisterIndirectWithPostIncrement) m_write(Long, 0, with, addr);
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionMOVEM_TO_REG_E(u32 Size, struct M68kEa* from) {
  auto list = m_extension(Word);
  auto addr = m_fetch(Long, from);

  for(u32 n = 0; n < (16); ++n) {
    if(!((list) >> (n) & 1)) continue;
    u32 index = from->mode == AddressRegisterIndirectWithPreDecrement ? 15 - n : n;

    if(from->mode == AddressRegisterIndirectWithPreDecrement) addr -= m_bytes(Size);
    auto data = m_read(Size, 0, 0, addr);
    data = m_sign(Size, data);
    index < 8 ? m_write(Long, 0, ((struct M68kDr) { (index) & 7 }), data) : m_write(Long, 0, ((struct M68kAr) { (index) & 7 }), data);
    if(from->mode != AddressRegisterIndirectWithPreDecrement) addr += m_bytes(Size);
  }

  //spurious extra word read cycle exclusive to MOVEM memory->register
  if(from->mode == AddressRegisterIndirectWithPreDecrement) addr -= 2;
  m_read(Word, 0, 0, addr);

  struct M68kAr with = { (from->reg) & 7 };
  if(from->mode == AddressRegisterIndirectWithPreDecrement ) m_write(Long, 0, with, addr);
  if(from->mode == AddressRegisterIndirectWithPostIncrement) m_write(Long, 0, with, addr);
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionMOVEP_DE(u32 Size, struct M68kDr from, struct M68kEa* to) {
  auto address = m_fetch(Size, to);
  auto data = m_read(Long, 0, 0, from);
  u32 shift = m_bits(Size);
  for(u32 _ = 0; _ < (m_bytes(Size)); ++_) {
    shift -= 8;
    m_write(Byte, 0, address, data >> shift);
    address += 2;
  }
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionMOVEP_ED(u32 Size, struct M68kEa* from, struct M68kDr to) {
  auto address = m_fetch(Size, from);
  auto data = m_read(Long, 0, 0, to);
  u32 shift = m_bits(Size);
  for(u32 _ = 0; _ < (m_bytes(Size)); ++_) {
    shift -= 8;
    data &= ~(0xffu << shift);
    data |= m_read(Byte, 0, 0, address) << shift;
    address += 2;
  }
  m_write(Long, 0, to, data);
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionMOVEQ_ID(u32 immediate, struct M68kDr to) {
  m_write(Long, 0, to, m_sign(Byte, immediate));

  m68k.r.c = 0;
  m68k.r.v = 0;
  m68k.r.z = m_clip(Byte, immediate) == 0;
  m68k.r.n = m_sign(Byte, immediate) < 0;
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionMOVE_FROM_SR_E(struct M68kEa* to) {
#ifdef M68K_SR_PRIVILEGED
  if(!m_supervisor()) return;
#endif
  auto data = m_readSR();
  m_read(Word, Hold, 0, to);
  m_prefetch();
  m_write(Word, 0, to, data);
  if(to->mode == DataRegisterDirect) m_idle(2);
}

static inline __attribute__((always_inline)) void instructionMOVE_TO_CCR_E(struct M68kEa* from) {
  auto data = m_read(Word, 0, 0, from);
  m_idle(4);
  m_writeCCR(data);
  m_idle(4); // Yacht indicates this as np but no additional read is counted?
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionMOVE_TO_SR_E(struct M68kEa* from) {
  if(m_supervisor()) {
    auto data = m_read(Word, 0, 0, from);
    m_idle(4);
    m_writeSR(data);
    m_idle(4); // Yacht indicates this as np but no additional read is counted?
    m_prefetch();
  }
}

static inline __attribute__((always_inline)) void instructionMOVE_FROM_USP_A(struct M68kAr to) {
  if(m_supervisor()) {
    m_write(Long, 0, to, m68k.r.sp);
    m_prefetch();
  }
}

static inline __attribute__((always_inline)) void instructionMOVE_TO_USP_A(struct M68kAr from) {
  if(m_supervisor()) {
    m68k.r.sp = m_read(Long, 0, 0, from);
    m_prefetch();
  }
}

static inline __attribute__((always_inline)) void instructionMULS_ED(struct M68kEa* from, struct M68kDr with) {
  auto source = m_read(Word, 0, 0, from);
  auto target = m_read(Word, 0, 0, with);
  auto result = (i16)source * (i16)target;
  m_prefetch();
  //+2 cycles per 0<>1 bit transition
  auto cycles = __builtin_popcount((u16) (source << 1) ^ source);
  m_idle(34 + cycles * 2);
  m_write(Long, 0, with, result);

  m68k.r.c = 0;
  m68k.r.v = 0;
  m68k.r.z = m_clip(Long, result) == 0;
  m68k.r.n = m_sign(Long, result) < 0;
}

static inline __attribute__((always_inline)) void instructionMULU_ED(struct M68kEa* from, struct M68kDr with) {
  auto source = m_read(Word, 0, 0, from);
  auto target = m_read(Word, 0, 0, with);
  auto result = source * target;
  m_prefetch();
  //+2 cycles per bit set
  auto cycles = __builtin_popcount(source);
  m_idle(34 + cycles * 2);
  m_write(Long, 0, with, result);

  m68k.r.c = 0;
  m68k.r.v = 0;
  m68k.r.z = m_clip(Long, result) == 0;
  m68k.r.n = m_sign(Long, result) < 0;
}

static inline __attribute__((always_inline)) void instructionNBCD_E(struct M68kEa* with) {
  auto source = m_read(Byte, Hold, 0, with);
  auto target = 0u;
  auto result = target - source - m68k.r.x;
  bool c = false;
  bool v = false;

  const bool adjustLo = (target ^ source ^ result) & 0x10;
  const bool adjustHi = result & 0x100;

  if(adjustLo) {
    auto previous = result;
    result -= 0x06;
    c  = (~previous & 0x80) & ( result & 0x80);
    v |= ( previous & 0x80) & (~result & 0x80);
  }

  if(adjustHi) {
    auto previous = result;
    result -= 0x60;
    c  = true;
    v |= (previous & 0x80) & (~result & 0x80);
  }

  m_prefetch();
  m_write(Byte, 0, with, result);
  if(with->mode == DataRegisterDirect || with->mode == AddressRegisterDirect) m_idle(2);

  m68k.r.c = c;
  m68k.r.v = v;
  m68k.r.z = m_clip(Byte, result) ? 0 : m68k.r.z;
  m68k.r.n = m_sign(Byte, result) < 0;
  m68k.r.x = m68k.r.c;
}

static inline __attribute__((always_inline)) void instructionNEG_E(u32 Size, struct M68kEa* with) {
  auto result = m_SUB(Size, 0, m_read(Size, Hold, 0, with), 0);
  m_prefetch();
  m_write(Size, 0, with, result);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect || with->mode == AddressRegisterDirect) m_idle(2);
  }
}

static inline __attribute__((always_inline)) void instructionNEGX_E(u32 Size, struct M68kEa* with) {
  auto result = m_SUB(Size, Extend, m_read(Size, Hold, 0, with), 0);
  m_prefetch();
  m_write(Size, 0, with, result);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect || with->mode == AddressRegisterDirect) m_idle(2);
  }
}

static inline __attribute__((always_inline)) void instructionNOP(void) {
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionNOT_E(u32 Size, struct M68kEa* with) {
  auto result = ~m_read(Size, Hold, 0, with);
  m_prefetch();
  m_write(Size, 0, with, result);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect || with->mode == AddressRegisterDirect) m_idle(2);
  }

  m68k.r.c = 0;
  m68k.r.v = 0;
  m68k.r.z = m_clip(Size, result) == 0;
  m68k.r.n = m_sign(Size, result) < 0;
}

static inline __attribute__((always_inline)) void instructionOR_ED(u32 Size, struct M68kEa* from, struct M68kDr with) {
  auto source = m_read(Size, 0, 0, from);
  auto target = m_read(Size, 0, 0, with);
  auto result = m_OR(Size, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
  if(Size == Long) {
    if(from->mode == DataRegisterDirect || from->mode == Immediate) {
      m_idle(4);
    } else {
      m_idle(2);
    }
  }
}

static inline __attribute__((always_inline)) void instructionOR_DE(u32 Size, struct M68kDr from, struct M68kEa* with) {
  auto source = m_read(Size, 0, 0, from);
  auto target = m_read(Size, Hold, 0, with);
  auto result = m_OR(Size, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionORI_E(u32 Size, struct M68kEa* with) {
  auto source = m_extension(Size);
  auto target = m_read(Size, Hold, 0, with);
  auto result = m_OR(Size, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(4);
  }
}

static inline __attribute__((always_inline)) void instructionORI_TO_CCR(void) {
  auto data = m_extension(Word);
  m_writeCCR(m_readCCR() | data);
  m_idle(8);
  m_read(Word, 0, 0, m68k.r.pc);
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionORI_TO_SR(void) {
  if(m_supervisor()) {
    auto data = m_extension(Word);
    m_writeSR(m_readSR() | data);
    m_idle(8);
    m_read(Word, 0, 0, m68k.r.pc);
    m_prefetch();
  }
}

static inline __attribute__((always_inline)) void instructionPEA_E(struct M68kEa* from) {
  auto data = m_fetch(Long, from);
  if(from->mode == AddressRegisterIndirectWithIndex || from->mode == ProgramCounterIndirectWithIndex) m_idle(2);
  if(from->mode == AbsoluteShortIndirect || from->mode == AbsoluteLongIndirect) {
    m_push(Long, data);
    m_prefetch();
  } else {
    m_prefetch();
    m_push(Long, data);
  }
}

static inline __attribute__((always_inline)) void instructionRESET(void) {
  if(m_supervisor()) {
    m68k.r.reset = 1;
    m_idle(128);
    m68k.r.reset = 0;
    m_prefetch();
  }
}

static inline __attribute__((always_inline)) void instructionROL_ID(u32 Size, u32 count, struct M68kDr with) {
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_ROL(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionROL_DD(u32 Size, struct M68kDr from, struct M68kDr with) {
  auto count = m_read(Long, 0, 0, from) & 63;
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_ROL(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionROL_E(struct M68kEa* with) {
  auto result = m_ROL(Word, m_read(Word, Hold, 0, with), 1);
  m_prefetch();
  m_write(Word, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionROR_ID(u32 Size, u32 count, struct M68kDr with) {
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_ROR(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionROR_DD(u32 Size, struct M68kDr from, struct M68kDr with) {
  auto count = m_read(Long, 0, 0, from) & 63;
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_ROR(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionROR_E(struct M68kEa* with) {
  auto result = m_ROR(Word, m_read(Word, Hold, 0, with), 1);
  m_prefetch();
  m_write(Word, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionROXL_ID(u32 Size, u32 count, struct M68kDr with) {
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_ROXL(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionROXL_DD(u32 Size, struct M68kDr from, struct M68kDr with) {
  auto count = m_read(Long, 0, 0, from) & 63;
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_ROXL(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionROXL_E(struct M68kEa* with) {
  auto result = m_ROXL(Word, m_read(Word, Hold, 0, with), 1);
  m_prefetch();
  m_write(Word, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionROXR_ID(u32 Size, u32 count, struct M68kDr with) {
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_ROXR(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionROXR_DD(u32 Size, struct M68kDr from, struct M68kDr with) {
  auto count = m_read(Long, 0, 0, from) & 63;
  m_prefetch();
  m_idle((Size != Long ? 2 : 4) + count * 2);
  auto result = m_ROXR(Size, m_read(Size, 0, 0, with), count);
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionROXR_E(struct M68kEa* with) {
  auto result = m_ROXR(Word, m_read(Word, Hold, 0, with), 1);
  m_prefetch();
  m_write(Word, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionRTE(void) {
#ifdef M68K_SCC68070
  m_rte070();
  return;
#endif
  if(m_supervisor()) {
    auto sr = m_pop(Word);
    m68k.r.pc = m_pop(Long);
    m_writeSR(sr);
    m_prefetch();
    m_prefetch();
  }
}

static inline __attribute__((always_inline)) void instructionRTR(void) {
  m_writeCCR(m_pop(Word));
  m68k.r.pc = m_pop(Long);
  m_prefetch();
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionRTS(void) {
  m68k.r.pc = m_pop(Long);
  m_prefetch();
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionSBCD_EE(struct M68kEa* from, struct M68kEa* with) {
  auto source = m_read(Byte, 0, 0, from);
  if(with->mode == AddressRegisterIndirectWithPreDecrement) m_looks(0);
  auto target = m_read(Byte, Hold, Fast, with);
  auto result = target - source - m68k.r.x;
  bool c = false;
  bool v = false;

  const bool adjustLo = (target ^ source ^ result) & 0x10;
  const bool adjustHi = result & 0x100;

  if(adjustLo) {
    auto previous = result;
    result -= 0x06;
    c  = (~previous & 0x80) & ( result & 0x80);
    v |= ( previous & 0x80) & (~result & 0x80);
  }

  if(adjustHi) {
    auto previous = result;
    result -= 0x60;
    c  = true;
    v |= (previous & 0x80) & (~result & 0x80);
  }

  m_prefetch();
  m_write(Byte, 0, with, result);
  if(with->mode == DataRegisterDirect) m_idle(2);

  m68k.r.c = c;
  m68k.r.v = v;
  m68k.r.z = m_clip(Byte, result) ? 0 : m68k.r.z;
  m68k.r.n = m_sign(Byte, result) < 0;
  m68k.r.x = m68k.r.c;
}

static inline __attribute__((always_inline)) void instructionSCC_IE(u32 test, struct M68kEa* to) {
  m_read(Byte, Hold, 0, to);
  m_prefetch();
  if(!m_condition(test)) {
    m_write(Byte, 0, to, 0);
  } else {
    m_write(Byte, 0, to, ~0);
    if(to->mode == DataRegisterDirect) m_idle(2);
  }
}

static inline __attribute__((always_inline)) void instructionSTOP(void) {
  if(m_supervisor()) {
    auto sr = m_extension(Word);
    m_writeSR(sr);
    m68k.r.stop = true;
    m_prefetch();
  }
}

static inline __attribute__((always_inline)) void instructionSUB_ED(u32 Size, struct M68kEa* from, struct M68kDr with) {
  auto source = m_read(Size, 0, 0, from);
  auto target = m_read(Size, 0, 0, with);
  auto result = m_SUB(Size, 0, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
  if(Size == Long) {
    if(from->mode == DataRegisterDirect || from->mode == AddressRegisterDirect || from->mode == Immediate) {
      m_idle(4);
    } else {
      m_idle(2);
    }
  }
}

static inline __attribute__((always_inline)) void instructionSUB_DE(u32 Size, struct M68kDr from, struct M68kEa* with) {
  auto source = m_read(Size, 0, 0, from);
  auto target = m_read(Size, Hold, 0, with);
  auto result = m_SUB(Size, 0, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
}

static inline __attribute__((always_inline)) void instructionSUBA_EA(u32 Size, struct M68kEa* from, struct M68kAr to) {
  auto source = m_sign(Size, m_read(Size, 0, 0, from));
  auto target = m_read(Long, 0, 0, to);
  m_prefetch();
  m_write(Long, 0, to, target - source);
  if(Size != Long || from->mode == DataRegisterDirect || from->mode == AddressRegisterDirect || from->mode == Immediate) {
    m_idle(4);
  } else {
    m_idle(2);
  }
}

static inline __attribute__((always_inline)) void instructionSUBI_E(u32 Size, struct M68kEa* with) {
  auto source = m_extension(Size);
  auto target = m_read(Size, Hold, 0, with);
  auto result = m_SUB(Size, 0, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(4);
  }
}

static inline __attribute__((always_inline)) void instructionSUBQ_IE(u32 Size, u32 immediate, struct M68kEa* with) {
  auto source = immediate;
  auto target = m_read(Size, Hold, 0, with);
  auto result = m_SUB(Size, 0, source, target);
  m_prefetch();
  m_write(Size, 0, with, result);
  if(Size == Long) {
    if(with->mode == DataRegisterDirect) m_idle(4);
  }
}

static inline __attribute__((always_inline)) void instructionSUBQ_IA(u32 Size, u32 immediate, struct M68kAr with) {
  auto result = m_read(Long, 0, 0, with) - immediate;
  m_prefetch();
  m_write(Long, 0, with, result);
  m_idle(4);
}

static inline __attribute__((always_inline)) void instructionSUBX_EE(u32 Size, struct M68kEa* from, struct M68kEa* with) {
  auto source = m_read(Size, 0, 0, from);
  if(Size != Long && with->mode == AddressRegisterIndirectWithPreDecrement) m_looks(0);
  auto target = m_read(Size, Hold, Fast, with);
  auto result = m_SUB(Size, Extend, source, target);
  if(Size == Long) {
    if(with->mode == AddressRegisterIndirectWithPreDecrement) {
      m_looks(0);
      m_write(Word, 0, with, result >>  0);
      m_prefetch();
      m_write(Word, 0, with, result >>  16);
    } else {
      m_prefetch();
      m_write(Long, 0, with, result);
      m_idle(4);
    }
  } else {
    m_prefetch();
    m_write(Size, 0, with, result);
  }
}

static inline __attribute__((always_inline)) void instructionSWAP_D(struct M68kDr with) {
  auto result = m_read(Long, 0, 0, with);
  result = result >> 16 | result << 16;
  m_write(Long, 0, with, result);

  m68k.r.c = 0;
  m68k.r.v = 0;
  m68k.r.z = m_clip(Long, result) == 0;
  m68k.r.n = m_sign(Long, result) < 0;
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionTAS_E(struct M68kEa* with) {
  u32 data;

  if(M68K_LOCKABLE || with->mode == DataRegisterDirect) {
    data = m_read(Byte, Hold, 0, with);
    if(with->mode != DataRegisterDirect) m_idle(2);
    m_write(Byte, 0, with, data | 0x80);
    m_prefetch();
  } else {
    //Mega Drive models 1&2 have a bug that prevents TAS write from taking effect
    //this bugged behavior is required for certain software to function correctly
    data = m_read(Byte, 0, 0, with);
    m_idle(2+4); // 2 idle + 4 write (skipped)
    m_prefetch();
  }

  m68k.r.c = 0;
  m68k.r.v = 0;
  m68k.r.z = m_clip(Byte, data) == 0;
  m68k.r.n = m_sign(Byte, data) < 0;
}

static inline __attribute__((always_inline)) void instructionTRAP_I(u32 vector) {
  m_prefetched();
  return m_exception(Exception_Trap, 32 + vector, m68k.r.i);
}

static inline __attribute__((always_inline)) void instructionTRAPV(void) {
  if(m68k.r.v) {
    m_prefetched();
    return m_exception(Exception_Overflow, Vector_Overflow, 0);
  }
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionTST_E(u32 Size, struct M68kEa* from) {
  auto data = m_read(Size, 0, 0, from);
  m68k.r.c = 0;
  m68k.r.v = 0;
  m68k.r.z = m_clip(Size, data) == 0;
  m68k.r.n = m_sign(Size, data) < 0;
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionUNLK_A(struct M68kAr with) {
  auto sp = ((struct M68kAr) { (7) & 7 });
  m_write(Long, 0, sp, m_read(Long, 0, 0, with));
  m_write(Long, 0, with, m_pop(Long));
  m_prefetch();
}

static inline __attribute__((always_inline)) void instructionEXT_D(u32 Size, struct M68kDr with) {
  if(Size == Word) instructionEXT_D_Word(with);
  if(Size == Long) instructionEXT_D_Long(with);
}

static void m68kBuildTable(void) {
  //ABCD
  for(u32 treg = 0; treg < (8); ++treg)
  for(u32 sreg = 0; sreg < (8); ++sreg) {
    u32 opcode = 0xc100 | treg << 9 | sreg << 0;

    struct M68kEa dataWith = m_ea(DataRegisterDirect, treg);
    struct M68kEa dataFrom = m_ea(DataRegisterDirect, sreg);
    m68kBind(opcode | 0 << 3, 1, m_packEa(dataFrom), m_packEa(dataWith));

    struct M68kEa addressWith = m_ea(AddressRegisterIndirectWithPreDecrement, treg);
    struct M68kEa addressFrom = m_ea(AddressRegisterIndirectWithPreDecrement, sreg);
    m68kBind(opcode | 1 << 3, 1, m_packEa(addressFrom), m_packEa(addressWith));
  }

  //ADD
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xd000 | dreg << 9 | mode << 3 | reg << 0;
    if(mode == 7 && reg >= 5) continue;

    struct M68kEa from = m_ea(mode, reg);
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 2, m_packEa(from), with.number);
    m68kBind(opcode | 1 << 6, 3, m_packEa(from), with.number);
    m68kBind(opcode | 2 << 6, 4, m_packEa(from), with.number);

    if(mode == 1) m68kOps[opcode | 0 << 6].handler = 0;
  }

  //ADD
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xd100 | dreg << 9 | mode << 3 | reg << 0;
    if(mode <= 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kDr from = { (dreg) & 7 };
    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 5, from.number, m_packEa(with));
    m68kBind(opcode | 1 << 6, 6, from.number, m_packEa(with));
    m68kBind(opcode | 2 << 6, 7, from.number, m_packEa(with));
  }

  //ADDA
  for(u32 areg = 0; areg < (8); ++areg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xd0c0 | areg << 9 | mode << 3 | reg << 0;
    if(mode == 7 && reg >= 5) continue;

    struct M68kAr with = { (areg) & 7 };
    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode | 0 << 8, 8, m_packEa(from), with.number);
    m68kBind(opcode | 1 << 8, 9, m_packEa(from), with.number);
  }

  //ADDI
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x0600 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 10, m_packEa(with), 0);
    m68kBind(opcode | 1 << 6, 11, m_packEa(with), 0);
    m68kBind(opcode | 2 << 6, 12, m_packEa(with), 0);
  }

  //ADDQ
  for(u32 data = 0; data < (8); ++data)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x5000 | data << 9 | mode << 3 | reg << 0;
    if(mode == 7 && reg >= 2) continue;

    u32 immediate = data ? (u32)data : (u32)8;
    if(mode != 1) {
      struct M68kEa with = m_ea(mode, reg);
      m68kBind(opcode | 0 << 6, 13, immediate, m_packEa(with));
      m68kBind(opcode | 1 << 6, 14, immediate, m_packEa(with));
      m68kBind(opcode | 2 << 6, 15, immediate, m_packEa(with));
    } else {
      struct M68kAr with = { (reg) & 7 };
      m68kBind(opcode | 1 << 6, 16, immediate, with.number);
      m68kBind(opcode | 2 << 6, 17, immediate, with.number);
    }
  }

  //ADDX
  for(u32 xreg = 0; xreg < (8); ++xreg)
  for(u32 yreg = 0; yreg < (8); ++yreg) {
    u32 opcode = 0xd100 | xreg << 9 | yreg << 0;

    struct M68kEa dataWith = m_ea(DataRegisterDirect, xreg);
    struct M68kEa dataFrom = m_ea(DataRegisterDirect, yreg);
    m68kBind(opcode | 0 << 6 | 0 << 3, 18, m_packEa(dataFrom), m_packEa(dataWith));
    m68kBind(opcode | 1 << 6 | 0 << 3, 19, m_packEa(dataFrom), m_packEa(dataWith));
    m68kBind(opcode | 2 << 6 | 0 << 3, 20, m_packEa(dataFrom), m_packEa(dataWith));

    struct M68kEa addressWith = m_ea(AddressRegisterIndirectWithPreDecrement, xreg);
    struct M68kEa addressFrom = m_ea(AddressRegisterIndirectWithPreDecrement, yreg);
    m68kBind(opcode | 0 << 6 | 1 << 3, 18, m_packEa(addressFrom), m_packEa(addressWith));
    m68kBind(opcode | 1 << 6 | 1 << 3, 19, m_packEa(addressFrom), m_packEa(addressWith));
    m68kBind(opcode | 2 << 6 | 1 << 3, 20, m_packEa(addressFrom), m_packEa(addressWith));
  }

  //AND
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xc000 | dreg << 9 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 5)) continue;

    struct M68kEa from = m_ea(mode, reg);
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 21, m_packEa(from), with.number);
    m68kBind(opcode | 1 << 6, 22, m_packEa(from), with.number);
    m68kBind(opcode | 2 << 6, 23, m_packEa(from), with.number);
  }

  //AND
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xc100 | dreg << 9 | mode << 3 | reg << 0;
    if(mode <= 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kDr from = { (dreg) & 7 };
    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 24, from.number, m_packEa(with));
    m68kBind(opcode | 1 << 6, 25, from.number, m_packEa(with));
    m68kBind(opcode | 2 << 6, 26, from.number, m_packEa(with));
  }

  //ANDI
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x0200 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 27, m_packEa(with), 0);
    m68kBind(opcode | 1 << 6, 28, m_packEa(with), 0);
    m68kBind(opcode | 2 << 6, 29, m_packEa(with), 0);
  }

  //ANDI_TO_CCR
  { u32 opcode = 0x023c;

    m68kBind(opcode, 30, 0, 0);
  }

  //ANDI_TO_SR
  { u32 opcode = 0x027c;

    m68kBind(opcode, 31, 0, 0);
  }

  //ASL (immediate)
  for(u32 immediate = 0; immediate < (8); ++immediate)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe100 | immediate << 9 | dreg << 0;

    u32 count = immediate ? (u32)immediate : (u32)8;
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 32, count, with.number);
    m68kBind(opcode | 1 << 6, 33, count, with.number);
    m68kBind(opcode | 2 << 6, 34, count, with.number);
  }

  //ASL (register)
  for(u32 sreg = 0; sreg < (8); ++sreg)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe120 | sreg << 9 | dreg << 0;

    struct M68kDr from = { (sreg) & 7 };
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 35, from.number, with.number);
    m68kBind(opcode | 1 << 6, 36, from.number, with.number);
    m68kBind(opcode | 2 << 6, 37, from.number, with.number);
  }

  //ASL (effective address)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xe1c0 | mode << 3 | reg << 0;
    if(mode <= 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode, 38, m_packEa(with), 0);
  }

  //ASR (immediate)
  for(u32 immediate = 0; immediate < (8); ++immediate)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe000 | immediate << 9 | dreg << 0;

    u32 count = immediate ? (u32)immediate : (u32)8;
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 39, count, with.number);
    m68kBind(opcode | 1 << 6, 40, count, with.number);
    m68kBind(opcode | 2 << 6, 41, count, with.number);
  }

  //ASR (register)
  for(u32 sreg = 0; sreg < (8); ++sreg)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe020 | sreg << 9 | dreg << 0;

    struct M68kDr from = { (sreg) & 7 };
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 42, from.number, with.number);
    m68kBind(opcode | 1 << 6, 43, from.number, with.number);
    m68kBind(opcode | 2 << 6, 44, from.number, with.number);
  }

  //ASR (effective address)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xe0c0 | mode << 3 | reg << 0;
    if(mode <= 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode, 45, m_packEa(with), 0);
  }

  //BCC
  for(u32 test = 0; test < ( 16); ++test)
  for(u32 displacement = 0; displacement < (256); ++displacement) {
    if(test <= 1) continue;

    u32 opcode = 0x6000 | test << 8 | displacement << 0;

    m68kBind(opcode, 46, test, displacement);
  }

  //BCHG (register)
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x0140 | dreg << 9 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kDr bit = { (dreg) & 7 };
    struct M68kEa with = m_ea(mode, reg);
    if(mode == 0) m68kBind(opcode, 47, bit.number, m_packEa(with));
    if(mode != 0) m68kBind(opcode, 48, bit.number, m_packEa(with));
  }

  //BCHG (immediate)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x0840 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    if(mode == 0) m68kBind(opcode, 49, m_packEa(with), 0);
    if(mode != 0) m68kBind(opcode, 50, m_packEa(with), 0);
  }

  //BCLR (register)
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x0180 | dreg << 9 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kDr bit = { (dreg) & 7 };
    struct M68kEa with = m_ea(mode, reg);
    if(mode == 0) m68kBind(opcode, 51, bit.number, m_packEa(with));
    if(mode != 0) m68kBind(opcode, 52, bit.number, m_packEa(with));
  }

  //BCLR (immediate)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x0880 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    if(mode == 0) m68kBind(opcode, 53, m_packEa(with), 0);
    if(mode != 0) m68kBind(opcode, 54, m_packEa(with), 0);
  }

  //BRA
  for(u32 displacement = 0; displacement < (256); ++displacement) {
    u32 opcode = 0x6000 | displacement << 0;

    m68kBind(opcode, 55, displacement, 0);
  }

  //BSET (register)
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x01c0 | dreg << 9 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kDr bit = { (dreg) & 7 };
    struct M68kEa with = m_ea(mode, reg);
    if(mode == 0) m68kBind(opcode, 56, bit.number, m_packEa(with));
    if(mode != 0) m68kBind(opcode, 57, bit.number, m_packEa(with));
  }

  //BSET (immediate)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x08c0 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    if(mode == 0) m68kBind(opcode, 58, m_packEa(with), 0);
    if(mode != 0) m68kBind(opcode, 59, m_packEa(with), 0);
  }

  //BSR
  for(u32 displacement = 0; displacement < (256); ++displacement) {
    u32 opcode = 0x6100 | displacement << 0;

    m68kBind(opcode, 60, displacement, 0);
  }

  //BTST (register)
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x0100 | dreg << 9 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 5)) continue;

    struct M68kDr bit = { (dreg) & 7 };
    struct M68kEa with = m_ea(mode, reg);
    if(mode == 0) m68kBind(opcode, 61, bit.number, m_packEa(with));
    if(mode != 0) m68kBind(opcode, 62, bit.number, m_packEa(with));
  }

  //BTST (immediate)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x0800 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 4)) continue;

    struct M68kEa with = m_ea(mode, reg);
    if(mode == 0) m68kBind(opcode, 63, m_packEa(with), 0);
    if(mode != 0) m68kBind(opcode, 64, m_packEa(with), 0);
  }

  //CHK
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x4180 | dreg << 9 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 5)) continue;

    struct M68kDr compare = { (dreg) & 7 };
    struct M68kEa maximum = m_ea(mode, reg);
    m68kBind(opcode, 65, compare.number, m_packEa(maximum));
  }

  //CLR
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x4200 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 66, m_packEa(with), 0);
    m68kBind(opcode | 1 << 6, 67, m_packEa(with), 0);
    m68kBind(opcode | 2 << 6, 68, m_packEa(with), 0);
  }

  //CMP
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xb000 | dreg << 9 | mode << 3 | reg << 0;
    if(mode == 7 && reg >= 5) continue;

    struct M68kDr with = { (dreg) & 7 };
    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 69, m_packEa(from), with.number);
    m68kBind(opcode | 1 << 6, 70, m_packEa(from), with.number);
    m68kBind(opcode | 2 << 6, 71, m_packEa(from), with.number);

    if(mode == 1) m68kOps[opcode | 0 << 6].handler = 0;
  }

  //CMPA
  for(u32 areg = 0; areg < (8); ++areg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xb0c0 | areg << 9 | mode << 3 | reg << 0;
    if(mode == 7 && reg >= 5) continue;

    struct M68kAr with = { (areg) & 7 };
    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode | 0 << 8, 72, m_packEa(from), with.number);
    m68kBind(opcode | 1 << 8, 73, m_packEa(from), with.number);
  }

  //CMPI
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x0c00 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 74, m_packEa(with), 0);
    m68kBind(opcode | 1 << 6, 75, m_packEa(with), 0);
    m68kBind(opcode | 2 << 6, 76, m_packEa(with), 0);
  }

  //CMPM
  for(u32 xreg = 0; xreg < (8); ++xreg)
  for(u32 yreg = 0; yreg < (8); ++yreg) {
    u32 opcode = 0xb108 | xreg << 9 | yreg << 0;

    struct M68kEa with = m_ea(AddressRegisterIndirectWithPostIncrement, xreg);
    struct M68kEa from = m_ea(AddressRegisterIndirectWithPostIncrement, yreg);
    m68kBind(opcode | 0 << 6, 77, m_packEa(from), m_packEa(with));
    m68kBind(opcode | 1 << 6, 78, m_packEa(from), m_packEa(with));
    m68kBind(opcode | 2 << 6, 79, m_packEa(from), m_packEa(with));
  }

  //DBCC
  for(u32 condition = 0; condition < (16); ++condition)
  for(u32 dreg = 0; dreg < ( 8); ++dreg) {
    u32 opcode = 0x50c8 | condition << 8 | dreg << 0;

    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode, 80, condition, with.number);
  }

  //DIVS
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x81c0 | dreg << 9 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 5)) continue;

    struct M68kDr with = { (dreg) & 7 };
    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode, 81, m_packEa(from), with.number);
  }

  //DIVU
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x80c0 | dreg << 9 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 5)) continue;

    struct M68kDr with = { (dreg) & 7 };
    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode, 82, m_packEa(from), with.number);
  }

  //EOR
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xb100 | dreg << 9 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kDr from = { (dreg) & 7 };
    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 83, from.number, m_packEa(with));
    m68kBind(opcode | 1 << 6, 84, from.number, m_packEa(with));
    m68kBind(opcode | 2 << 6, 85, from.number, m_packEa(with));
  }

  //EORI
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x0a00 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 86, m_packEa(with), 0);
    m68kBind(opcode | 1 << 6, 87, m_packEa(with), 0);
    m68kBind(opcode | 2 << 6, 88, m_packEa(with), 0);
  }

  //EORI_TO_CCR
  { u32 opcode = 0x0a3c;

    m68kBind(opcode, 89, 0, 0);
  }

  //EORI_TO_SR
  { u32 opcode = 0x0a7c;

    m68kBind(opcode, 90, 0, 0);
  }

  //EXG
  for(u32 xreg = 0; xreg < (8); ++xreg)
  for(u32 yreg = 0; yreg < (8); ++yreg) {
    u32 opcode = 0xc140 | xreg << 9 | yreg << 0;

    struct M68kDr x = { (xreg) & 7 };
    struct M68kDr y = { (yreg) & 7 };
    m68kBind(opcode, 91, x.number, y.number);
  }

  //EXG
  for(u32 xreg = 0; xreg < (8); ++xreg)
  for(u32 yreg = 0; yreg < (8); ++yreg) {
    u32 opcode = 0xc148 | xreg << 9 | yreg << 0;

    struct M68kAr x = { (xreg) & 7 };
    struct M68kAr y = { (yreg) & 7 };
    m68kBind(opcode, 92, x.number, y.number);
  }

  //EXG
  for(u32 xreg = 0; xreg < (8); ++xreg)
  for(u32 yreg = 0; yreg < (8); ++yreg) {
    u32 opcode = 0xc188 | xreg << 9 | yreg << 0;

    struct M68kDr x = { (xreg) & 7 };
    struct M68kAr y = { (yreg) & 7 };
    m68kBind(opcode, 93, x.number, y.number);
  }

  //EXT
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0x4880 | dreg << 0;

    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 94, with.number, 0);
    m68kBind(opcode | 1 << 6, 95, with.number, 0);
  }

  //ILLEGAL
  { u32 opcode = 0x4afc;

    m68kBind(opcode, 96, opcode, 0);
  }

  //JMP
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x4ec0 | mode << 3 | reg << 0;
    if(mode <= 1 || mode == 3 || mode == 4 || (mode == 7 && reg >= 4)) continue;

    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode, 97, m_packEa(from), 0);
  }

  //JSR
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x4e80 | mode << 3 | reg << 0;
    if(mode <= 1 || mode == 3 || mode == 4 || (mode == 7 && reg >= 4)) continue;

    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode, 98, m_packEa(from), 0);
  }

  //LEA
  for(u32 areg = 0; areg < (8); ++areg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x41c0 | areg << 9 | mode << 3 | reg << 0;
    if(mode <= 1 || mode == 3 || mode == 4 || (mode == 7 && reg >= 4)) continue;

    struct M68kAr to = { (areg) & 7 };
    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode, 99, m_packEa(from), to.number);
  }

  //LINK
  for(u32 areg = 0; areg < (8); ++areg) {
    u32 opcode = 0x4e50 | areg << 0;

    struct M68kAr with = { (areg) & 7 };
    m68kBind(opcode, 100, with.number, 0);
  }

  //LSL (immediate)
  for(u32 immediate = 0; immediate < (8); ++immediate)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe108 | immediate << 9 | dreg << 0;

    u32 count = immediate ? (u32)immediate : (u32)8;
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 101, count, with.number);
    m68kBind(opcode | 1 << 6, 102, count, with.number);
    m68kBind(opcode | 2 << 6, 103, count, with.number);
  }

  //LSL (register)
  for(u32 sreg = 0; sreg < (8); ++sreg)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe128 | sreg << 9 | dreg << 0;

    struct M68kDr from = { (sreg) & 7 };
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 104, from.number, with.number);
    m68kBind(opcode | 1 << 6, 105, from.number, with.number);
    m68kBind(opcode | 2 << 6, 106, from.number, with.number);
  }

  //LSL (effective address)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xe3c0 | mode << 3 | reg << 0;
    if(mode <= 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode, 107, m_packEa(with), 0);
  }

  //LSR (immediate)
  for(u32 immediate = 0; immediate < (8); ++immediate)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe008 | immediate << 9 | dreg << 0;

    u32 count = immediate ? (u32)immediate : (u32)8;
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 108, count, with.number);
    m68kBind(opcode | 1 << 6, 109, count, with.number);
    m68kBind(opcode | 2 << 6, 110, count, with.number);
  }

  //LSR (register)
  for(u32 sreg = 0; sreg < (8); ++sreg)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe028 | sreg << 9 | dreg << 0;

    struct M68kDr from = { (sreg) & 7 };
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 111, from.number, with.number);
    m68kBind(opcode | 1 << 6, 112, from.number, with.number);
    m68kBind(opcode | 2 << 6, 113, from.number, with.number);
  }

  //LSR (effective address)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xe2c0 | mode << 3 | reg << 0;
    if(mode <= 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode, 114, m_packEa(with), 0);
  }

  //MOVE
  for(u32 toReg = 0; toReg < (8); ++toReg)
  for(u32 toMode = 0; toMode < (8); ++toMode)
  for(u32 fromMode = 0; fromMode < (8); ++fromMode)
  for(u32 fromReg = 0; fromReg < (8); ++fromReg) {
    u32 opcode = 0x0000 | toReg << 9 | toMode << 6 | fromMode << 3 | fromReg << 0;
    if(toMode == 1 || (toMode == 7 && toReg >= 2)) continue;
    if(fromMode == 7 && fromReg >= 5) continue;

    struct M68kEa to = m_ea(toMode, toReg);
    struct M68kEa from = m_ea(fromMode, fromReg);
    m68kBind(opcode | 1 << 12, 115, m_packEa(from), m_packEa(to));
    m68kBind(opcode | 3 << 12, 116, m_packEa(from), m_packEa(to));
    m68kBind(opcode | 2 << 12, 117, m_packEa(from), m_packEa(to));

    if(fromMode == 1) m68kOps[opcode | 1 << 12].handler = 0;
  }

  //MOVEA
  for(u32 areg = 0; areg < (8); ++areg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x0040 | areg << 9 | mode << 3 | reg << 0;
    if(mode == 7 && reg >= 5) continue;

    struct M68kAr to = { (areg) & 7 };
    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode | 3 << 12, 118, m_packEa(from), to.number);
    m68kBind(opcode | 2 << 12, 119, m_packEa(from), to.number);
  }

  //MOVEM
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x4880 | mode << 3 | reg << 0;
    if(mode <= 1 || mode == 3 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa to = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 120, m_packEa(to), 0);
    m68kBind(opcode | 1 << 6, 121, m_packEa(to), 0);
  }

  //MOVEM
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x4c80 | mode << 3 | reg << 0;
    if(mode <= 1 || mode == 4 || (mode == 7 && reg >= 4)) continue;

    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 122, m_packEa(from), 0);
    m68kBind(opcode | 1 << 6, 123, m_packEa(from), 0);
  }

  //MOVEP
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 areg = 0; areg < (8); ++areg) {
    u32 opcode = 0x0188 | dreg << 9 | areg << 0;

    struct M68kDr from = { (dreg) & 7 };
    struct M68kEa to = m_ea(AddressRegisterIndirectWithDisplacement, areg);
    m68kBind(opcode | 0 << 6, 124, from.number, m_packEa(to));
    m68kBind(opcode | 1 << 6, 125, from.number, m_packEa(to));
  }

  //MOVEP
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 areg = 0; areg < (8); ++areg) {
    u32 opcode = 0x0108 | dreg << 9 | areg << 0;

    struct M68kDr to = { (dreg) & 7 };
    struct M68kEa from = m_ea(AddressRegisterIndirectWithDisplacement, areg);
    m68kBind(opcode | 0 << 6, 126, m_packEa(from), to.number);
    m68kBind(opcode | 1 << 6, 127, m_packEa(from), to.number);
  }

  //MOVEQ
  for(u32 dreg = 0; dreg < (  8); ++dreg)
  for(u32 immediate = 0; immediate < (256); ++immediate) {
    u32 opcode = 0x7000 | dreg << 9 | immediate << 0;

    struct M68kDr to = { (dreg) & 7 };
    m68kBind(opcode, 128, immediate, to.number);
  }

  //MOVE_FROM_SR
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x40c0 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa to = m_ea(mode, reg);
    m68kBind(opcode, 129, m_packEa(to), 0);
  }

  //MOVE_TO_CCR
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x44c0 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 5)) continue;

    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode, 130, m_packEa(from), 0);
  }

  //MOVE_TO_SR
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x46c0 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 5)) continue;

    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode, 131, m_packEa(from), 0);
  }

  //MOVE_FROM_USP
  for(u32 areg = 0; areg < (8); ++areg) {
    u32 opcode = 0x4e68 | areg << 0;

    struct M68kAr to = { (areg) & 7 };
    m68kBind(opcode, 132, to.number, 0);
  }

  //MOVE_TO_USP
  for(u32 areg = 0; areg < (8); ++areg) {
    u32 opcode = 0x4e60 | areg << 0;

    struct M68kAr from = { (areg) & 7 };
    m68kBind(opcode, 133, from.number, 0);
  }

  //MULS
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xc1c0 | dreg << 9 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 5)) continue;

    struct M68kDr with = { (dreg) & 7 };
    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode, 134, m_packEa(from), with.number);
  }

  //MULU
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xc0c0 | dreg << 9 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 5)) continue;

    struct M68kDr with = { (dreg) & 7 };
    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode, 135, m_packEa(from), with.number);
  }

  //NBCD
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x4800 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode, 136, m_packEa(with), 0);
  }

  //NEG
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x4400 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 137, m_packEa(with), 0);
    m68kBind(opcode | 1 << 6, 138, m_packEa(with), 0);
    m68kBind(opcode | 2 << 6, 139, m_packEa(with), 0);
  }

  //NEGX
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x4000 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 140, m_packEa(with), 0);
    m68kBind(opcode | 1 << 6, 141, m_packEa(with), 0);
    m68kBind(opcode | 2 << 6, 142, m_packEa(with), 0);
  }

  //NOP
  { u32 opcode = 0x4e71;

    m68kBind(opcode, 143, 0, 0);
  }

  //NOT
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x4600 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 144, m_packEa(with), 0);
    m68kBind(opcode | 1 << 6, 145, m_packEa(with), 0);
    m68kBind(opcode | 2 << 6, 146, m_packEa(with), 0);
  }

  //OR
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x8000 | dreg << 9 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 5)) continue;

    struct M68kEa from = m_ea(mode, reg);
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 147, m_packEa(from), with.number);
    m68kBind(opcode | 1 << 6, 148, m_packEa(from), with.number);
    m68kBind(opcode | 2 << 6, 149, m_packEa(from), with.number);
  }

  //OR
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x8100 | dreg << 9 | mode << 3 | reg << 0;
    if(mode <= 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kDr from = { (dreg) & 7 };
    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 150, from.number, m_packEa(with));
    m68kBind(opcode | 1 << 6, 151, from.number, m_packEa(with));
    m68kBind(opcode | 2 << 6, 152, from.number, m_packEa(with));
  }

  //ORI
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x0000 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 153, m_packEa(with), 0);
    m68kBind(opcode | 1 << 6, 154, m_packEa(with), 0);
    m68kBind(opcode | 2 << 6, 155, m_packEa(with), 0);
  }

  //ORI_TO_CCR
  { u32 opcode = 0x003c;

    m68kBind(opcode, 156, 0, 0);
  }

  //ORI_TO_SR
  { u32 opcode = 0x007c;

    m68kBind(opcode, 157, 0, 0);
  }

  //PEA
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x4840 | mode << 3 | reg << 0;
    if(mode <= 1 || mode == 3 || mode == 4 || (mode == 7 && reg >= 4)) continue;

    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode, 158, m_packEa(from), 0);
  }

  //RESET
  { u32 opcode = 0x4e70;

    m68kBind(opcode, 159, 0, 0);
  }

  //ROL (immediate)
  for(u32 immediate = 0; immediate < (8); ++immediate)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe118 | immediate << 9 | dreg << 0;

    u32 count = immediate ? (u32)immediate : (u32)8;
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 160, count, with.number);
    m68kBind(opcode | 1 << 6, 161, count, with.number);
    m68kBind(opcode | 2 << 6, 162, count, with.number);
  }

  //ROL (register)
  for(u32 sreg = 0; sreg < (8); ++sreg)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe138 | sreg << 9 | dreg << 0;

    struct M68kDr from = { (sreg) & 7 };
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 163, from.number, with.number);
    m68kBind(opcode | 1 << 6, 164, from.number, with.number);
    m68kBind(opcode | 2 << 6, 165, from.number, with.number);
  }

  //ROL (effective address)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xe7c0 | mode << 3 | reg << 0;
    if(mode <= 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode, 166, m_packEa(with), 0);
  }

  //ROR (immediate)
  for(u32 immediate = 0; immediate < (8); ++immediate)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe018 | immediate << 9 | dreg << 0;

    u32 count = immediate ? (u32)immediate : (u32)8;
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 167, count, with.number);
    m68kBind(opcode | 1 << 6, 168, count, with.number);
    m68kBind(opcode | 2 << 6, 169, count, with.number);
  }

  //ROR (register)
  for(u32 sreg = 0; sreg < (8); ++sreg)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe038 | sreg << 9 | dreg << 0;

    struct M68kDr from = { (sreg) & 7 };
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 170, from.number, with.number);
    m68kBind(opcode | 1 << 6, 171, from.number, with.number);
    m68kBind(opcode | 2 << 6, 172, from.number, with.number);
  }

  //ROR (effective address)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xe6c0 | mode << 3 | reg << 0;
    if(mode <= 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode, 173, m_packEa(with), 0);
  }

  //ROXL (immediate)
  for(u32 immediate = 0; immediate < (8); ++immediate)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe110 | immediate << 9 | dreg << 0;

    u32 count = immediate ? (u32)immediate : (u32)8;
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 174, count, with.number);
    m68kBind(opcode | 1 << 6, 175, count, with.number);
    m68kBind(opcode | 2 << 6, 176, count, with.number);
  }

  //ROXL (register)
  for(u32 sreg = 0; sreg < (8); ++sreg)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe130 | sreg << 9 | dreg << 0;

    struct M68kDr from = { (sreg) & 7 };
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 177, from.number, with.number);
    m68kBind(opcode | 1 << 6, 178, from.number, with.number);
    m68kBind(opcode | 2 << 6, 179, from.number, with.number);
  }

  //ROXL (effective address)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xe5c0 | mode << 3 | reg << 0;
    if(mode <= 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode, 180, m_packEa(with), 0);
  }

  //ROXR (immediate)
  for(u32 immediate = 0; immediate < (8); ++immediate)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe010 | immediate << 9 | dreg << 0;

    u32 count = immediate ? (u32)immediate : (u32)8;
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 181, count, with.number);
    m68kBind(opcode | 1 << 6, 182, count, with.number);
    m68kBind(opcode | 2 << 6, 183, count, with.number);
  }

  //ROXR (register)
  for(u32 sreg = 0; sreg < (8); ++sreg)
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0xe030 | sreg << 9 | dreg << 0;

    struct M68kDr from = { (sreg) & 7 };
    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 184, from.number, with.number);
    m68kBind(opcode | 1 << 6, 185, from.number, with.number);
    m68kBind(opcode | 2 << 6, 186, from.number, with.number);
  }

  //ROXR (effective address)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0xe4c0 | mode << 3 | reg << 0;
    if(mode <= 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode, 187, m_packEa(with), 0);
  }

  //RTE
  { u32 opcode = 0x4e73;

    m68kBind(opcode, 188, 0, 0);
  }

  //RTR
  { u32 opcode = 0x4e77;

    m68kBind(opcode, 189, 0, 0);
  }

  //RTS
  { u32 opcode = 0x4e75;

    m68kBind(opcode, 190, 0, 0);
  }

  //SBCD
  for(u32 treg = 0; treg < (8); ++treg)
  for(u32 sreg = 0; sreg < (8); ++sreg) {
    u32 opcode = 0x8100 | treg << 9 | sreg << 0;

    struct M68kEa dataWith = m_ea(DataRegisterDirect, treg);
    struct M68kEa dataFrom = m_ea(DataRegisterDirect, sreg);
    m68kBind(opcode | 0 << 3, 191, m_packEa(dataFrom), m_packEa(dataWith));

    struct M68kEa addressWith = m_ea(AddressRegisterIndirectWithPreDecrement, treg);
    struct M68kEa addressFrom = m_ea(AddressRegisterIndirectWithPreDecrement, sreg);
    m68kBind(opcode | 1 << 3, 191, m_packEa(addressFrom), m_packEa(addressWith));
  }

  //SCC
  for(u32 test = 0; test < (16); ++test)
  for(u32 mode = 0; mode < ( 8); ++mode)
  for(u32 reg = 0; reg < ( 8); ++reg) {
    u32 opcode = 0x50c0 | test << 8 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa to = m_ea(mode, reg);
    m68kBind(opcode, 192, test, m_packEa(to));
  }

  //STOP
  { u32 opcode = 0x4e72;

    m68kBind(opcode, 193, 0, 0);
  }

  //SUB
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x9000 | dreg << 9 | mode << 3 | reg << 0;
    if(mode == 7 && reg >= 5) continue;

    struct M68kEa from = m_ea(mode, reg);
    struct M68kDr to = { (dreg) & 7 };
    m68kBind(opcode | 0 << 6, 194, m_packEa(from), to.number);
    m68kBind(opcode | 1 << 6, 195, m_packEa(from), to.number);
    m68kBind(opcode | 2 << 6, 196, m_packEa(from), to.number);

    if(mode == 1) m68kOps[opcode | 0 << 6].handler = 0;
  }

  //SUB
  for(u32 dreg = 0; dreg < (8); ++dreg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x9100 | dreg << 9 | mode << 3 | reg << 0;
    if(mode <= 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kDr from = { (dreg) & 7 };
    struct M68kEa to = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 197, from.number, m_packEa(to));
    m68kBind(opcode | 1 << 6, 198, from.number, m_packEa(to));
    m68kBind(opcode | 2 << 6, 199, from.number, m_packEa(to));
  }

  //SUBA
  for(u32 areg = 0; areg < (8); ++areg)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x90c0 | areg << 9 | mode << 3 | reg << 0;
    if(mode == 7 && reg >= 5) continue;

    struct M68kAr to = { (areg) & 7 };
    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode | 0 << 8, 200, m_packEa(from), to.number);
    m68kBind(opcode | 1 << 8, 201, m_packEa(from), to.number);
  }

  //SUBI
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x0400 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 202, m_packEa(with), 0);
    m68kBind(opcode | 1 << 6, 203, m_packEa(with), 0);
    m68kBind(opcode | 2 << 6, 204, m_packEa(with), 0);
  }

  //SUBQ
  for(u32 data = 0; data < (8); ++data)
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x5100 | data << 9 | mode << 3 | reg << 0;
    if(mode == 7 && reg >= 2) continue;

    u32 immediate = data ? (u32)data : (u32)8;
    if(mode != 1) {
      struct M68kEa with = m_ea(mode, reg);
      m68kBind(opcode | 0 << 6, 205, immediate, m_packEa(with));
      m68kBind(opcode | 1 << 6, 206, immediate, m_packEa(with));
      m68kBind(opcode | 2 << 6, 207, immediate, m_packEa(with));
    } else {
      struct M68kAr with = { (reg) & 7 };
      m68kBind(opcode | 1 << 6, 208, immediate, with.number);
      m68kBind(opcode | 2 << 6, 209, immediate, with.number);
    }
  }

  //SUBX
  for(u32 treg = 0; treg < (8); ++treg)
  for(u32 sreg = 0; sreg < (8); ++sreg) {
    u32 opcode = 0x9100 | treg << 9 | sreg << 0;

    struct M68kEa dataWith = m_ea(DataRegisterDirect, treg);
    struct M68kEa dataFrom = m_ea(DataRegisterDirect, sreg);
    m68kBind(opcode | 0 << 6 | 0 << 3, 210, m_packEa(dataFrom), m_packEa(dataWith));
    m68kBind(opcode | 1 << 6 | 0 << 3, 211, m_packEa(dataFrom), m_packEa(dataWith));
    m68kBind(opcode | 2 << 6 | 0 << 3, 212, m_packEa(dataFrom), m_packEa(dataWith));

    struct M68kEa addressWith = m_ea(AddressRegisterIndirectWithPreDecrement, treg);
    struct M68kEa addressFrom = m_ea(AddressRegisterIndirectWithPreDecrement, sreg);
    m68kBind(opcode | 0 << 6 | 1 << 3, 210, m_packEa(addressFrom), m_packEa(addressWith));
    m68kBind(opcode | 1 << 6 | 1 << 3, 211, m_packEa(addressFrom), m_packEa(addressWith));
    m68kBind(opcode | 2 << 6 | 1 << 3, 212, m_packEa(addressFrom), m_packEa(addressWith));
  }

  //SWAP
  for(u32 dreg = 0; dreg < (8); ++dreg) {
    u32 opcode = 0x4840 | dreg << 0;

    struct M68kDr with = { (dreg) & 7 };
    m68kBind(opcode, 213, with.number, 0);
  }

  //TAS
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x4ac0 | mode << 3 | reg << 0;
    if(mode == 1 || (mode == 7 && reg >= 2)) continue;

    struct M68kEa with = m_ea(mode, reg);
    m68kBind(opcode, 214, m_packEa(with), 0);
  }

  //TRAP
  for(u32 vector = 0; vector < (16); ++vector) {
    u32 opcode = 0x4e40 | vector << 0;

    m68kBind(opcode, 215, vector, 0);
  }

  //TRAPV
  { u32 opcode = 0x4e76;

    m68kBind(opcode, 216, 0, 0);
  }

  //TST
  for(u32 mode = 0; mode < (8); ++mode)
  for(u32 reg = 0; reg < (8); ++reg) {
    u32 opcode = 0x4a00 | mode << 3 | reg << 0;
    if(mode == 1 || mode == 7 && reg >= 2) continue;

    struct M68kEa from = m_ea(mode, reg);
    m68kBind(opcode | 0 << 6, 217, m_packEa(from), 0);
    m68kBind(opcode | 1 << 6, 218, m_packEa(from), 0);
    m68kBind(opcode | 2 << 6, 219, m_packEa(from), 0);

    if(mode == 1) m68kOps[opcode | 0 << 6].handler = 0;
  }

  //UNLK
  for(u32 areg = 0; areg < (8); ++areg) {
    u32 opcode = 0x4e58 | areg << 0;

    struct M68kAr with = { (areg) & 7 };
    m68kBind(opcode, 220, with.number, 0);
  }

  //ILLEGAL
  for(u32 opcode = 0; opcode < (65536); ++opcode) {
    if(m68kOps[opcode].handler) continue;
    m68kBind(opcode, 96, opcode, 0);
  }


}

static inline __attribute__((always_inline)) void m68kExecute(const struct M68kOp* op) {
	struct M68kEa a, b;
	(void) a, (void) b;
	switch (op->handler) {
	case 1: a = m_unpackEa(op->a); b = m_unpackEa(op->b); instructionABCD_EE(&a, &b); return;
	case 2: a = m_unpackEa(op->a); instructionADD_ED(Byte, &a, (struct M68kDr) { (u8) op->b }); return;
	case 3: a = m_unpackEa(op->a); instructionADD_ED(Word, &a, (struct M68kDr) { (u8) op->b }); return;
	case 4: a = m_unpackEa(op->a); instructionADD_ED(Long, &a, (struct M68kDr) { (u8) op->b }); return;
	case 5: b = m_unpackEa(op->b); instructionADD_DE(Byte, (struct M68kDr) { (u8) op->a }, &b); return;
	case 6: b = m_unpackEa(op->b); instructionADD_DE(Word, (struct M68kDr) { (u8) op->a }, &b); return;
	case 7: b = m_unpackEa(op->b); instructionADD_DE(Long, (struct M68kDr) { (u8) op->a }, &b); return;
	case 8: a = m_unpackEa(op->a); instructionADDA_EA(Word, &a, (struct M68kAr) { (u8) op->b }); return;
	case 9: a = m_unpackEa(op->a); instructionADDA_EA(Long, &a, (struct M68kAr) { (u8) op->b }); return;
	case 10: a = m_unpackEa(op->a); instructionADDI_E(Byte, &a); return;
	case 11: a = m_unpackEa(op->a); instructionADDI_E(Word, &a); return;
	case 12: a = m_unpackEa(op->a); instructionADDI_E(Long, &a); return;
	case 13: b = m_unpackEa(op->b); instructionADDQ_IE(Byte, op->a, &b); return;
	case 14: b = m_unpackEa(op->b); instructionADDQ_IE(Word, op->a, &b); return;
	case 15: b = m_unpackEa(op->b); instructionADDQ_IE(Long, op->a, &b); return;
	case 16: instructionADDQ_IA(Word, op->a, (struct M68kAr) { (u8) op->b }); return;
	case 17: instructionADDQ_IA(Long, op->a, (struct M68kAr) { (u8) op->b }); return;
	case 18: a = m_unpackEa(op->a); b = m_unpackEa(op->b); instructionADDX_EE(Byte, &a, &b); return;
	case 19: a = m_unpackEa(op->a); b = m_unpackEa(op->b); instructionADDX_EE(Word, &a, &b); return;
	case 20: a = m_unpackEa(op->a); b = m_unpackEa(op->b); instructionADDX_EE(Long, &a, &b); return;
	case 21: a = m_unpackEa(op->a); instructionAND_ED(Byte, &a, (struct M68kDr) { (u8) op->b }); return;
	case 22: a = m_unpackEa(op->a); instructionAND_ED(Word, &a, (struct M68kDr) { (u8) op->b }); return;
	case 23: a = m_unpackEa(op->a); instructionAND_ED(Long, &a, (struct M68kDr) { (u8) op->b }); return;
	case 24: b = m_unpackEa(op->b); instructionAND_DE(Byte, (struct M68kDr) { (u8) op->a }, &b); return;
	case 25: b = m_unpackEa(op->b); instructionAND_DE(Word, (struct M68kDr) { (u8) op->a }, &b); return;
	case 26: b = m_unpackEa(op->b); instructionAND_DE(Long, (struct M68kDr) { (u8) op->a }, &b); return;
	case 27: a = m_unpackEa(op->a); instructionANDI_E(Byte, &a); return;
	case 28: a = m_unpackEa(op->a); instructionANDI_E(Word, &a); return;
	case 29: a = m_unpackEa(op->a); instructionANDI_E(Long, &a); return;
	case 30: instructionANDI_TO_CCR(); return;
	case 31: instructionANDI_TO_SR(); return;
	case 32: instructionASL_ID(Byte, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 33: instructionASL_ID(Word, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 34: instructionASL_ID(Long, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 35: instructionASL_DD(Byte, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 36: instructionASL_DD(Word, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 37: instructionASL_DD(Long, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 38: a = m_unpackEa(op->a); instructionASL_E(&a); return;
	case 39: instructionASR_ID(Byte, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 40: instructionASR_ID(Word, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 41: instructionASR_ID(Long, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 42: instructionASR_DD(Byte, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 43: instructionASR_DD(Word, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 44: instructionASR_DD(Long, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 45: a = m_unpackEa(op->a); instructionASR_E(&a); return;
	case 46: instructionBCC_II(op->a, op->b); return;
	case 47: b = m_unpackEa(op->b); instructionBCHG_DE(Long, (struct M68kDr) { (u8) op->a }, &b); return;
	case 48: b = m_unpackEa(op->b); instructionBCHG_DE(Byte, (struct M68kDr) { (u8) op->a }, &b); return;
	case 49: a = m_unpackEa(op->a); instructionBCHG_E(Long, &a); return;
	case 50: a = m_unpackEa(op->a); instructionBCHG_E(Byte, &a); return;
	case 51: b = m_unpackEa(op->b); instructionBCLR_DE(Long, (struct M68kDr) { (u8) op->a }, &b); return;
	case 52: b = m_unpackEa(op->b); instructionBCLR_DE(Byte, (struct M68kDr) { (u8) op->a }, &b); return;
	case 53: a = m_unpackEa(op->a); instructionBCLR_E(Long, &a); return;
	case 54: a = m_unpackEa(op->a); instructionBCLR_E(Byte, &a); return;
	case 55: instructionBRA_I(op->a); return;
	case 56: b = m_unpackEa(op->b); instructionBSET_DE(Long, (struct M68kDr) { (u8) op->a }, &b); return;
	case 57: b = m_unpackEa(op->b); instructionBSET_DE(Byte, (struct M68kDr) { (u8) op->a }, &b); return;
	case 58: a = m_unpackEa(op->a); instructionBSET_E(Long, &a); return;
	case 59: a = m_unpackEa(op->a); instructionBSET_E(Byte, &a); return;
	case 60: instructionBSR_I(op->a); return;
	case 61: b = m_unpackEa(op->b); instructionBTST_DE(Long, (struct M68kDr) { (u8) op->a }, &b); return;
	case 62: b = m_unpackEa(op->b); instructionBTST_DE(Byte, (struct M68kDr) { (u8) op->a }, &b); return;
	case 63: a = m_unpackEa(op->a); instructionBTST_E(Long, &a); return;
	case 64: a = m_unpackEa(op->a); instructionBTST_E(Byte, &a); return;
	case 65: b = m_unpackEa(op->b); instructionCHK_DE((struct M68kDr) { (u8) op->a }, &b); return;
	case 66: a = m_unpackEa(op->a); instructionCLR_E(Byte, &a); return;
	case 67: a = m_unpackEa(op->a); instructionCLR_E(Word, &a); return;
	case 68: a = m_unpackEa(op->a); instructionCLR_E(Long, &a); return;
	case 69: a = m_unpackEa(op->a); instructionCMP_ED(Byte, &a, (struct M68kDr) { (u8) op->b }); return;
	case 70: a = m_unpackEa(op->a); instructionCMP_ED(Word, &a, (struct M68kDr) { (u8) op->b }); return;
	case 71: a = m_unpackEa(op->a); instructionCMP_ED(Long, &a, (struct M68kDr) { (u8) op->b }); return;
	case 72: a = m_unpackEa(op->a); instructionCMPA_EA(Word, &a, (struct M68kAr) { (u8) op->b }); return;
	case 73: a = m_unpackEa(op->a); instructionCMPA_EA(Long, &a, (struct M68kAr) { (u8) op->b }); return;
	case 74: a = m_unpackEa(op->a); instructionCMPI_E(Byte, &a); return;
	case 75: a = m_unpackEa(op->a); instructionCMPI_E(Word, &a); return;
	case 76: a = m_unpackEa(op->a); instructionCMPI_E(Long, &a); return;
	case 77: a = m_unpackEa(op->a); b = m_unpackEa(op->b); instructionCMPM_EE(Byte, &a, &b); return;
	case 78: a = m_unpackEa(op->a); b = m_unpackEa(op->b); instructionCMPM_EE(Word, &a, &b); return;
	case 79: a = m_unpackEa(op->a); b = m_unpackEa(op->b); instructionCMPM_EE(Long, &a, &b); return;
	case 80: instructionDBCC_ID(op->a, (struct M68kDr) { (u8) op->b }); return;
	case 81: a = m_unpackEa(op->a); instructionDIVS_ED(&a, (struct M68kDr) { (u8) op->b }); return;
	case 82: a = m_unpackEa(op->a); instructionDIVU_ED(&a, (struct M68kDr) { (u8) op->b }); return;
	case 83: b = m_unpackEa(op->b); instructionEOR_DE(Byte, (struct M68kDr) { (u8) op->a }, &b); return;
	case 84: b = m_unpackEa(op->b); instructionEOR_DE(Word, (struct M68kDr) { (u8) op->a }, &b); return;
	case 85: b = m_unpackEa(op->b); instructionEOR_DE(Long, (struct M68kDr) { (u8) op->a }, &b); return;
	case 86: a = m_unpackEa(op->a); instructionEORI_E(Byte, &a); return;
	case 87: a = m_unpackEa(op->a); instructionEORI_E(Word, &a); return;
	case 88: a = m_unpackEa(op->a); instructionEORI_E(Long, &a); return;
	case 89: instructionEORI_TO_CCR(); return;
	case 90: instructionEORI_TO_SR(); return;
	case 91: instructionEXG_DD((struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 92: instructionEXG_AA((struct M68kAr) { (u8) op->a }, (struct M68kAr) { (u8) op->b }); return;
	case 93: instructionEXG_DA((struct M68kDr) { (u8) op->a }, (struct M68kAr) { (u8) op->b }); return;
	case 94: instructionEXT_D(Word, (struct M68kDr) { (u8) op->a }); return;
	case 95: instructionEXT_D(Long, (struct M68kDr) { (u8) op->a }); return;
	case 96: instructionILLEGAL_I(op->a); return;
	case 97: a = m_unpackEa(op->a); instructionJMP_E(&a); return;
	case 98: a = m_unpackEa(op->a); instructionJSR_E(&a); return;
	case 99: a = m_unpackEa(op->a); instructionLEA_EA(&a, (struct M68kAr) { (u8) op->b }); return;
	case 100: instructionLINK_A((struct M68kAr) { (u8) op->a }); return;
	case 101: instructionLSL_ID(Byte, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 102: instructionLSL_ID(Word, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 103: instructionLSL_ID(Long, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 104: instructionLSL_DD(Byte, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 105: instructionLSL_DD(Word, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 106: instructionLSL_DD(Long, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 107: a = m_unpackEa(op->a); instructionLSL_E(&a); return;
	case 108: instructionLSR_ID(Byte, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 109: instructionLSR_ID(Word, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 110: instructionLSR_ID(Long, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 111: instructionLSR_DD(Byte, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 112: instructionLSR_DD(Word, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 113: instructionLSR_DD(Long, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 114: a = m_unpackEa(op->a); instructionLSR_E(&a); return;
	case 115: a = m_unpackEa(op->a); b = m_unpackEa(op->b); instructionMOVE_EE(Byte, &a, &b); return;
	case 116: a = m_unpackEa(op->a); b = m_unpackEa(op->b); instructionMOVE_EE(Word, &a, &b); return;
	case 117: a = m_unpackEa(op->a); b = m_unpackEa(op->b); instructionMOVE_EE(Long, &a, &b); return;
	case 118: a = m_unpackEa(op->a); instructionMOVEA_EA(Word, &a, (struct M68kAr) { (u8) op->b }); return;
	case 119: a = m_unpackEa(op->a); instructionMOVEA_EA(Long, &a, (struct M68kAr) { (u8) op->b }); return;
	case 120: a = m_unpackEa(op->a); instructionMOVEM_TO_MEM_E(Word, &a); return;
	case 121: a = m_unpackEa(op->a); instructionMOVEM_TO_MEM_E(Long, &a); return;
	case 122: a = m_unpackEa(op->a); instructionMOVEM_TO_REG_E(Word, &a); return;
	case 123: a = m_unpackEa(op->a); instructionMOVEM_TO_REG_E(Long, &a); return;
	case 124: b = m_unpackEa(op->b); instructionMOVEP_DE(Word, (struct M68kDr) { (u8) op->a }, &b); return;
	case 125: b = m_unpackEa(op->b); instructionMOVEP_DE(Long, (struct M68kDr) { (u8) op->a }, &b); return;
	case 126: a = m_unpackEa(op->a); instructionMOVEP_ED(Word, &a, (struct M68kDr) { (u8) op->b }); return;
	case 127: a = m_unpackEa(op->a); instructionMOVEP_ED(Long, &a, (struct M68kDr) { (u8) op->b }); return;
	case 128: instructionMOVEQ_ID(op->a, (struct M68kDr) { (u8) op->b }); return;
	case 129: a = m_unpackEa(op->a); instructionMOVE_FROM_SR_E(&a); return;
	case 130: a = m_unpackEa(op->a); instructionMOVE_TO_CCR_E(&a); return;
	case 131: a = m_unpackEa(op->a); instructionMOVE_TO_SR_E(&a); return;
	case 132: instructionMOVE_FROM_USP_A((struct M68kAr) { (u8) op->a }); return;
	case 133: instructionMOVE_TO_USP_A((struct M68kAr) { (u8) op->a }); return;
	case 134: a = m_unpackEa(op->a); instructionMULS_ED(&a, (struct M68kDr) { (u8) op->b }); return;
	case 135: a = m_unpackEa(op->a); instructionMULU_ED(&a, (struct M68kDr) { (u8) op->b }); return;
	case 136: a = m_unpackEa(op->a); instructionNBCD_E(&a); return;
	case 137: a = m_unpackEa(op->a); instructionNEG_E(Byte, &a); return;
	case 138: a = m_unpackEa(op->a); instructionNEG_E(Word, &a); return;
	case 139: a = m_unpackEa(op->a); instructionNEG_E(Long, &a); return;
	case 140: a = m_unpackEa(op->a); instructionNEGX_E(Byte, &a); return;
	case 141: a = m_unpackEa(op->a); instructionNEGX_E(Word, &a); return;
	case 142: a = m_unpackEa(op->a); instructionNEGX_E(Long, &a); return;
	case 143: instructionNOP(); return;
	case 144: a = m_unpackEa(op->a); instructionNOT_E(Byte, &a); return;
	case 145: a = m_unpackEa(op->a); instructionNOT_E(Word, &a); return;
	case 146: a = m_unpackEa(op->a); instructionNOT_E(Long, &a); return;
	case 147: a = m_unpackEa(op->a); instructionOR_ED(Byte, &a, (struct M68kDr) { (u8) op->b }); return;
	case 148: a = m_unpackEa(op->a); instructionOR_ED(Word, &a, (struct M68kDr) { (u8) op->b }); return;
	case 149: a = m_unpackEa(op->a); instructionOR_ED(Long, &a, (struct M68kDr) { (u8) op->b }); return;
	case 150: b = m_unpackEa(op->b); instructionOR_DE(Byte, (struct M68kDr) { (u8) op->a }, &b); return;
	case 151: b = m_unpackEa(op->b); instructionOR_DE(Word, (struct M68kDr) { (u8) op->a }, &b); return;
	case 152: b = m_unpackEa(op->b); instructionOR_DE(Long, (struct M68kDr) { (u8) op->a }, &b); return;
	case 153: a = m_unpackEa(op->a); instructionORI_E(Byte, &a); return;
	case 154: a = m_unpackEa(op->a); instructionORI_E(Word, &a); return;
	case 155: a = m_unpackEa(op->a); instructionORI_E(Long, &a); return;
	case 156: instructionORI_TO_CCR(); return;
	case 157: instructionORI_TO_SR(); return;
	case 158: a = m_unpackEa(op->a); instructionPEA_E(&a); return;
	case 159: instructionRESET(); return;
	case 160: instructionROL_ID(Byte, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 161: instructionROL_ID(Word, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 162: instructionROL_ID(Long, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 163: instructionROL_DD(Byte, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 164: instructionROL_DD(Word, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 165: instructionROL_DD(Long, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 166: a = m_unpackEa(op->a); instructionROL_E(&a); return;
	case 167: instructionROR_ID(Byte, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 168: instructionROR_ID(Word, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 169: instructionROR_ID(Long, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 170: instructionROR_DD(Byte, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 171: instructionROR_DD(Word, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 172: instructionROR_DD(Long, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 173: a = m_unpackEa(op->a); instructionROR_E(&a); return;
	case 174: instructionROXL_ID(Byte, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 175: instructionROXL_ID(Word, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 176: instructionROXL_ID(Long, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 177: instructionROXL_DD(Byte, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 178: instructionROXL_DD(Word, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 179: instructionROXL_DD(Long, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 180: a = m_unpackEa(op->a); instructionROXL_E(&a); return;
	case 181: instructionROXR_ID(Byte, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 182: instructionROXR_ID(Word, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 183: instructionROXR_ID(Long, op->a, (struct M68kDr) { (u8) op->b }); return;
	case 184: instructionROXR_DD(Byte, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 185: instructionROXR_DD(Word, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 186: instructionROXR_DD(Long, (struct M68kDr) { (u8) op->a }, (struct M68kDr) { (u8) op->b }); return;
	case 187: a = m_unpackEa(op->a); instructionROXR_E(&a); return;
	case 188: instructionRTE(); return;
	case 189: instructionRTR(); return;
	case 190: instructionRTS(); return;
	case 191: a = m_unpackEa(op->a); b = m_unpackEa(op->b); instructionSBCD_EE(&a, &b); return;
	case 192: b = m_unpackEa(op->b); instructionSCC_IE(op->a, &b); return;
	case 193: instructionSTOP(); return;
	case 194: a = m_unpackEa(op->a); instructionSUB_ED(Byte, &a, (struct M68kDr) { (u8) op->b }); return;
	case 195: a = m_unpackEa(op->a); instructionSUB_ED(Word, &a, (struct M68kDr) { (u8) op->b }); return;
	case 196: a = m_unpackEa(op->a); instructionSUB_ED(Long, &a, (struct M68kDr) { (u8) op->b }); return;
	case 197: b = m_unpackEa(op->b); instructionSUB_DE(Byte, (struct M68kDr) { (u8) op->a }, &b); return;
	case 198: b = m_unpackEa(op->b); instructionSUB_DE(Word, (struct M68kDr) { (u8) op->a }, &b); return;
	case 199: b = m_unpackEa(op->b); instructionSUB_DE(Long, (struct M68kDr) { (u8) op->a }, &b); return;
	case 200: a = m_unpackEa(op->a); instructionSUBA_EA(Word, &a, (struct M68kAr) { (u8) op->b }); return;
	case 201: a = m_unpackEa(op->a); instructionSUBA_EA(Long, &a, (struct M68kAr) { (u8) op->b }); return;
	case 202: a = m_unpackEa(op->a); instructionSUBI_E(Byte, &a); return;
	case 203: a = m_unpackEa(op->a); instructionSUBI_E(Word, &a); return;
	case 204: a = m_unpackEa(op->a); instructionSUBI_E(Long, &a); return;
	case 205: b = m_unpackEa(op->b); instructionSUBQ_IE(Byte, op->a, &b); return;
	case 206: b = m_unpackEa(op->b); instructionSUBQ_IE(Word, op->a, &b); return;
	case 207: b = m_unpackEa(op->b); instructionSUBQ_IE(Long, op->a, &b); return;
	case 208: instructionSUBQ_IA(Word, op->a, (struct M68kAr) { (u8) op->b }); return;
	case 209: instructionSUBQ_IA(Long, op->a, (struct M68kAr) { (u8) op->b }); return;
	case 210: a = m_unpackEa(op->a); b = m_unpackEa(op->b); instructionSUBX_EE(Byte, &a, &b); return;
	case 211: a = m_unpackEa(op->a); b = m_unpackEa(op->b); instructionSUBX_EE(Word, &a, &b); return;
	case 212: a = m_unpackEa(op->a); b = m_unpackEa(op->b); instructionSUBX_EE(Long, &a, &b); return;
	case 213: instructionSWAP_D((struct M68kDr) { (u8) op->a }); return;
	case 214: a = m_unpackEa(op->a); instructionTAS_E(&a); return;
	case 215: instructionTRAP_I(op->a); return;
	case 216: instructionTRAPV(); return;
	case 217: a = m_unpackEa(op->a); instructionTST_E(Byte, &a); return;
	case 218: a = m_unpackEa(op->a); instructionTST_E(Word, &a); return;
	case 219: a = m_unpackEa(op->a); instructionTST_E(Long, &a); return;
	case 220: instructionUNLK_A((struct M68kAr) { (u8) op->a }); return;
	}
}
