// Made by tools/z80gen.py from ares's Z80 (component/processor/z80); edit that, not this.

static void instructionADC_a_irr(u16* x);
static void instructionADC_a_n(void);
static void instructionADC_a_r(u8* x);
static void instructionADC_hl_rr(u16* x);
static void instructionADD_a_irr(u16* x);
static void instructionADD_a_n(void);
static void instructionADD_a_r(u8* x);
static void instructionADD_hl_rr(u16* x);
static void instructionAND_a_irr(u16* x);
static void instructionAND_a_n(void);
static void instructionAND_a_r(u8* x);
static void instructionBIT_o_irr_r(unsigned bit, u16* addr, u8* x);
static void instructionBIT_o_r(unsigned bit, u8* x);
static void instructionCALL_c_nn(bool c);
static void instructionCCF(void);
static void instructionCP_a_irr(u16* x);
static void instructionCP_a_n(void);
static void instructionCP_a_r(u8* x);
static void instructionCPD(void);
static void instructionCPDR(void);
static void instructionCPI(void);
static void instructionCPIR(void);
static void instructionCPL(void);
static void instructionDAA(void);
static void instructionDEC_irr(u16* x);
static void instructionDEC_r(u8* x);
static void instructionDEC_rr(u16* x);
static void instructionDI(void);
static void instructionDJNZ_e(void);
static void instructionEI(void);
static void instructionEX_irr_rr(u16* x, u16* y);
static void instructionEX_rr_rr(u16* x, u16* y);
static void instructionEXX(void);
static void instructionHALT(void);
static void instructionIM_o(unsigned code);
static void instructionIN_a_in(void);
static void instructionIN_r_ic(u8* x);
static void instructionINC_irr(u16* x);
static void instructionINC_r(u8* x);
static void instructionINC_rr(u16* x);
static void instructionIND(void);
static void instructionINDR(void);
static void instructionINI(void);
static void instructionINIR(void);
static void instructionJP_c_nn(bool c);
static void instructionJP_rr(u16* x);
static void instructionJR_c_e(bool c);
static void instructionLD_a_inn(void);
static void instructionLD_a_irr(u16* x);
static void instructionLD_inn_a(void);
static void instructionLD_inn_rr(u16* x);
static void instructionLD_irr_a(u16* x);
static void instructionLD_irr_n(u16* x);
static void instructionLD_irr_r(u16* x, u8* y);
static void instructionLD_r_n(u8* x);
static void instructionLD_r_irr(u8* x, u16* y);
static void instructionLD_r_r(u8* x, u8* y);
static void instructionLD_r_r1(u8* x, u8* y);
static void instructionLD_r_r2(u8* x, u8* y);
static void instructionLD_rr_inn(u16* x);
static void instructionLD_rr_nn(u16* x);
static void instructionLD_sp_rr(u16* x);
static void instructionLDD(void);
static void instructionLDDR(void);
static void instructionLDI(void);
static void instructionLDIR(void);
static void instructionNEG(void);
static void instructionNOP(void);
static void instructionOR_a_irr(u16* x);
static void instructionOR_a_n(void);
static void instructionOR_a_r(u8* x);
static void instructionOTDR(void);
static void instructionOTIR(void);
static void instructionOUT_ic_r(u8* x);
static void instructionOUT_ic(void);
static void instructionOUT_in_a(void);
static void instructionOUTD(void);
static void instructionOUTI(void);
static void instructionPOP_rr(u16* x);
static void instructionPUSH_rr(u16* x);
static void instructionRES_o_irr_r(unsigned bit, u16* addr, u8* x);
static void instructionRES_o_r(unsigned bit, u8* x);
static void instructionRET(void);
static void instructionRET_c(bool c);
static void instructionRETI(void);
static void instructionRETN(void);
static void instructionRL_irr_r(u16* addr, u8* x);
static void instructionRL_r(u8* x);
static void instructionRLA(void);
static void instructionRLC_irr_r(u16* addr, u8* x);
static void instructionRLC_r(u8* x);
static void instructionRLCA(void);
static void instructionRLD(void);
static void instructionRR_irr_r(u16* addr, u8* x);
static void instructionRR_r(u8* x);
static void instructionRRA(void);
static void instructionRRC_irr_r(u16* addr, u8* x);
static void instructionRRC_r(u8* x);
static void instructionRRCA(void);
static void instructionRRD(void);
static void instructionRST_o(unsigned vector);
static void instructionSBC_a_irr(u16* x);
static void instructionSBC_a_n(void);
static void instructionSBC_a_r(u8* x);
static void instructionSBC_hl_rr(u16* x);
static void instructionSCF(void);
static void instructionSET_o_irr_r(unsigned bit, u16* addr, u8* x);
static void instructionSET_o_r(unsigned bit, u8* x);
static void instructionSLA_irr_r(u16* addr, u8* x);
static void instructionSLA_r(u8* x);
static void instructionSLL_irr_r(u16* addr, u8* x);
static void instructionSLL_r(u8* x);
static void instructionSRA_irr_r(u16* addr, u8* x);
static void instructionSRA_r(u8* x);
static void instructionSRL_irr_r(u16* addr, u8* x);
static void instructionSRL_r(u8* x);
static void instructionSUB_a_irr(u16* x);
static void instructionSUB_a_n(void);
static void instructionSUB_a_r(u8* x);
static void instructionXOR_a_irr(u16* x);
static void instructionXOR_a_n(void);
static void instructionXOR_a_r(u8* x);

static void instructionADC_a_irr(u16* x) { Q = 1;
  A = aluADD(A, zread(displace((*x), 5)), CF);
}

static void instructionADC_a_n(void) { Q = 1;
  A = aluADD(A, zoperand(), CF);
}

static void instructionADC_a_r(u8* x) { Q = 1;
  A = aluADD(A, (*x), CF);
}

static void instructionADC_hl_rr(u16* x) { Q = 1;
  WZ = HL + 1;
  zwaitAt(3, z80.ir.word, 0);
  auto lo = aluADD(HL >> 0, (*x) >> 0, CF);
  zwaitAt(4, z80.ir.word, 0);
  auto hi = aluADD(HL >> 8, (*x) >> 8, CF);
  HL = hi << 8 | lo << 0;
  ZF = HL == 0;
}

static void instructionADD_a_irr(u16* x) { Q = 1;
  A = aluADD(A, zread(displace((*x), 5)), 0);
}

static void instructionADD_a_n(void) { Q = 1;
  A = aluADD(A, zoperand(), 0);
}

static void instructionADD_a_r(u8* x) { Q = 1;
  A = aluADD(A, (*x), 0);
}

static void instructionADD_hl_rr(u16* x) { Q = 1;
  WZ = HL + 1;
  bool vf = VF, zf = ZF, sf = SF;
  zwaitAt(3, z80.ir.word, 0);
  auto lo = aluADD(HL >> 0, (*x) >> 0, 0);
  zwaitAt(4, z80.ir.word, 0);
  auto hi = aluADD(HL >> 8, (*x) >> 8, CF);
  HL = hi << 8 | lo << 0;
  VF = vf, ZF = zf, SF = sf;  //restore unaffected flags
}

static void instructionAND_a_irr(u16* x) { Q = 1;
  A = aluAND(A, zread(displace((*x), 5)));
}

static void instructionAND_a_n(void) { Q = 1;
  A = aluAND(A, zoperand());
}

static void instructionAND_a_r(u8* x) { Q = 1;
  A = aluAND(A, (*x));
}

static void instructionBIT_o_irr_r(unsigned bit, u16* addr, u8* x) { Q = 1;
  (*x) = aluBIT(bit, zread((*addr)));
  zwaitAt(1, (*addr), 0);
  XF = BIT(WZH, 3);
  YF = BIT(WZH, 5);
}

static void instructionBIT_o_r(unsigned bit, u8* x) { Q = 1;
  aluBIT(bit, (*x));
}

static void instructionCALL_c_nn(bool c) { Q = 0;
  WZ = zoperands();
  if(!c) return;
  zwaitAt(1, PC - 1, 0);
  zpush(PC);
  PC = WZ;
  r800Called();
}

static void instructionCCF(void) {
  if(Q) XF = 0, YF = 0;
  HF = CF;
  CF = !CF;
  NF = 0;
  XF = XF | BIT(A, 3);
  YF = YF | BIT(A, 5);
  Q = 1;
}

static void instructionCP_a_irr(u16* x) { Q = 1;
  aluCP(A, zread(displace((*x), 5)));
}

static void instructionCP_a_n(void) { Q = 1;
  aluCP(A, zoperand());
}

static void instructionCP_a_r(u8* x) { Q = 1;
  aluCP(A, (*x));
}

static void instructionCPD(void) { Q = 1;
  WZ--;
  u8 data = zread(_HL--);
  zwaitAt(5, _HL + 1, 1);
  u8 n = A - data;
  NF = 1;
  VF = --BC != 0;
  HF = BIT((u8) (A ^ data ^ n), 4);
  XF = BIT((u8) (n - HF), 3);
  YF = BIT((u8) (n - HF), 1);
  ZF = n == 0;
  SF = BIT(n, 7);
}

static void instructionCPDR(void) { Q = 1;
  instructionCPD();
  if(!BC || ZF) return;
  zwaitAt(5, _HL + 1, 2);
  PC -= 2;
  WZ = PC + 1;
  XF = BIT(PC, 11);
  YF = BIT(PC, 13);
}

static void instructionCPI(void) { Q = 1;
  WZ++;
  u8 data = zread(_HL++);
  zwaitAt(5, _HL - 1, 1);
  u8 n = A - data;
  NF = 1;
  VF = --BC != 0;
  HF = BIT((u8) (A ^ data ^ n), 4);
  XF = BIT((u8) (n - HF), 3);
  YF = BIT((u8) (n - HF), 1);
  ZF = n == 0;
  SF = BIT(n, 7);
}

static void instructionCPIR(void) { Q = 1;
  instructionCPI();
  if(!BC || ZF) return;
  zwaitAt(5, _HL - 1, 2);
  PC -= 2;
  WZ = PC + 1;
  XF = BIT(PC, 11);
  YF = BIT(PC, 13);
}

static void instructionCPL(void) { Q = 1;
  A = ~A;

  NF = 1;
  XF = BIT(A, 3);
  HF = 1;
  YF = BIT(A, 5);
}

static void instructionDAA(void) { Q = 1;
  auto a = A;
  if(CF || (BITS(A, 0, 7) > 0x99)) { A += NF ? -0x60 : 0x60; CF = 1; }
  if(HF || (BITS(A, 0, 3) > 0x09)) { A += NF ? -0x06 : 0x06; }

  PF = zparity(A);
  XF = BIT(A, 3);
  HF = BIT((u8) (A ^ a), 4);
  YF = BIT(A, 5);
  ZF = A == 0;
  SF = BIT(A, 7);
}

static void instructionDEC_irr(u16* x) { Q = 1;
  auto addr = displace((*x), 5);
  auto data = zread(addr);
  zwaitAt(1, addr, 1);
  zwrite(addr, aluDEC(data));
}

static void instructionDEC_r(u8* x) { Q = 1;
  (*x) = aluDEC((*x));
}

static void instructionDEC_rr(u16* x) { Q = 0;
  zwaitAt(2, z80.ir.word, 0);
  (*x)--;
}

static void instructionDI(void) { Q = 0;
  r800Wait(1);
  IFF1 = 0;
  IFF2 = 0;
}

static void instructionDJNZ_e(void) { Q = 0;
  zwaitAt(1, z80.ir.word, 0);
  auto displacement = (i8)zoperand();
  if(!--B) return;
  r800Branch();
  zwaitAt(5, PC - 1, 1);
  WZ = PC + displacement;
  PC = WZ;
}

static void instructionEI(void) { Q = 0;
  IFF1 = 1;
  IFF2 = 1;
  EI = 1;  //ignore maskable interrupts until after the next instruction
}

static void instructionEX_irr_rr(u16* x, u16* y) { Q = 0;
  WZL = zread((*x) + 0);
  WZH = zread((*x) + 1);
  zwaitAt(1, (*x) + 1, 0);
  r800Turn((*x));
  zwrite((*x) + 0, (*y) >> 0);
  zwrite((*x) + 1, (*y) >> 8);
  zwaitAt(2, (*x), 0);
  (*y) = WZ;
}

static void instructionEX_rr_rr(u16* x, u16* y) { Q = 0;
  swap((*x), (*y));
}

static void instructionEXX(void) { Q = 0;
  swap(BC, BC_);
  swap(DE, DE_);
  swap(_HL, HL_);
}

static void instructionHALT(void) { Q = 0;
  r800Wait(1);
  HALT = 1;
}

static void instructionIM_o(unsigned code) { Q = 0;
  r800Wait(1);
  IM = code;
}

static void instructionIN_a_in(void) { Q = 0;
  WZL = zoperand();
  WZH = A;
  r800Wait(1);
  A = zin(WZ++);
}

static void instructionIN_r_ic(u8* x) { Q = 1;
  r800Wait(1);
  (*x) = aluIN(zin(BC));
  WZ = BC + 1;
}

static void instructionINC_irr(u16* x) { Q = 1;
  auto addr = displace((*x), 5);
  auto data = zread(addr);
  zwaitAt(1, addr, 1);
  zwrite(addr, aluINC(data));
}

static void instructionINC_r(u8* x) { Q = 1;
  (*x) = aluINC((*x));
}

static void instructionINC_rr(u16* x) { Q = 0;
  zwaitAt(2, z80.ir.word, 0);
  (*x)++;
}

static void instructionIND(void) { Q = 1;
  WZ = BC - 1;
  zwaitAt(1, z80.ir.word, 0);
  auto data = zin(BC);
  B--;
  zwrite(_HL--, data);
  CF = BIT((u16) ((u8) (C - 1) + data), 8);
  NF = BIT(data, 7);
  PF = zparity((u8) (C - 1) + data & 7 ^ B);
  XF = BIT(B, 3);
  HF = CF;
  YF = BIT(B, 5);
  ZF = B == 0;
  SF = BIT(B, 7);
}

static void instructionINDR(void) { Q = 1;
  instructionIND();
  if(!B) return;
  zwaitAt(5, _HL + 1, 0);
  PC -= 2;
  WZ = PC + 1;
  XF = BIT(PC, 11);
  YF = BIT(PC, 13);

  if(CF && NF) {
    PF = PF == zparity(B-1 & 7);
    HF = (B & 0xf) == 0;
  }
  if(CF && !NF) {
    PF = PF == zparity(B+1 & 7);
    HF = (B & 0xf) == 0xf;
  }
  if(!CF) {
    PF = PF == zparity(B+0 & 7);
  }
}

static void instructionINI(void) { Q = 1;
  WZ = BC + 1;
  zwaitAt(1, z80.ir.word, 0);
  auto data = zin(BC);
  B--;
  zwrite(_HL++, data);
  CF = BIT((u16) ((u8) (C + 1) + data), 8);
  NF = BIT(data, 7);
  PF = zparity((u8) (C + 1) + data & 7 ^ B);
  XF = BIT(B, 3);
  HF = CF;
  YF = BIT(B, 5);
  ZF = B == 0;
  SF = BIT(B, 7);
}

static void instructionINIR(void) { Q = 1;
  instructionINI();
  if(!B) return;
  zwaitAt(5, _HL - 1, 0);
  PC -= 2;
  WZ = PC + 1;
  XF = BIT(PC, 11);
  YF = BIT(PC, 13);

  if(CF && NF) {
    PF = PF == zparity(B-1 & 7);
    HF = (B & 0xf) == 0;
  }
  if(CF && !NF) {
    PF = PF == zparity(B+1 & 7);
    HF = (B & 0xf) == 0xf;
  }
  if(!CF) {
    PF = PF == zparity(B+0 & 7);
  }
}

static void instructionJP_c_nn(bool c) { Q = 0;
  WZ = zoperands();
  if(!c) return;
  r800Jump();
  PC = WZ;
}

static void instructionJP_rr(u16* x) { Q = 0;
  PC = (*x);
  r800Jump();
}

static void instructionJR_c_e(bool c) { Q = 0;
  auto displacement = (i8)zoperand();
  if(!c) return;
  r800Branch();
  zwaitAt(5, PC - 1, 1);
  WZ = PC + displacement;
  PC = WZ;
}

static void instructionLD_a_inn(void) { Q = 0;
  WZ = zoperands();
  A = zread(WZ++);
}

static void instructionLD_a_irr(u16* x) { Q = 0;
  WZ = (*x);
  A = zread((*x));
  WZ++;
}

static void instructionLD_inn_a(void) { Q = 0;
  WZ = zoperands();
  zwrite(WZ++, A);
  WZH = A;
}

static void instructionLD_inn_rr(u16* x) { Q = 0;
  WZ = zoperands();
  zwrite(WZ + 0, (*x) >> 0);
  zwrite(WZ + 1, (*x) >> 8);
  WZ++;
}

static void instructionLD_irr_a(u16* x) { Q = 0;
  WZ = (*x);
  zwrite((*x), A);
  WZL++;
  WZH = A;
}

static void instructionLD_irr_n(u16* x) { Q = 0;
  auto addr = displace((*x), 0); // special case: defer wait cycles (overlap with n fetch)
  auto data = zoperand();
  if(&(*x) == &z80.ix.word || &(*x) == &z80.iy.word) zwaitAt(2, PC - 1, 0);
  zwrite(addr, data);
}

static void instructionLD_irr_r(u16* x, u8* y) { Q = 0;
  zwrite(displace((*x), 5), (*y));
}

static void instructionLD_r_n(u8* x) { Q = 0;
  (*x) = zoperand();
}

static void instructionLD_r_irr(u8* x, u16* y) { Q = 0;
  (*x) = zread(displace((*y), 5));
}

static void instructionLD_r_r(u8* x, u8* y) { Q = 0;
  (*x) = (*y);
}

static void instructionLD_r_r1(u8* x, u8* y) { Q = 0;
  zwaitAt(1, z80.ir.word, 0);
  (*x) = (*y);
}

static void instructionLD_r_r2(u8* x, u8* y) { Q = 1;
  zwaitAt(1, z80.ir.word, 0);
  (*x) = (*y);
  NF = 0;
  PF = IFF2;
  XF = BIT((*x), 3);
  HF = 0;
  YF = BIT((*x), 5);
  ZF = (*x) == 0;
  SF = BIT((*x), 7);
  P = mosfet == MOSFET_NMOS;
}

static void instructionLD_rr_inn(u16* x) { Q = 0;
  WZ = zoperands();
  (*x) = (u16) (((*x) & ~(0xff << 0)) | zread(WZ) << 0);
  WZ++;
  (*x) = (u16) (((*x) & ~(0xff << 8)) | zread(WZ) << 8);
}

static void instructionLD_rr_nn(u16* x) { Q = 0;
  (*x) = zoperands();
}

static void instructionLD_sp_rr(u16* x) { Q = 0;
  zwaitAt(2, z80.ir.word, 0);
  SP = (*x);
}

static void instructionLDD(void) { Q = 1;
  auto data = zread(_HL--);
  zwrite(DE--, data);
  zwaitAt(2, DE + 1, 0);
  NF = 0;
  VF = --BC != 0;
  XF = BIT((u8) (A + data), 3);
  HF = 0;
  YF = BIT((u8) (A + data), 1);
}

static void instructionLDDR(void) { Q = 1;
  instructionLDD();
  if(!BC) return;
  zwaitAt(5, DE + 1, 0);
  PC -= 2;
  WZ = PC + 1;
  XF = BIT(PC, 11);
  YF = BIT(PC, 13);
}

static void instructionLDI(void) { Q = 1;
  auto data = zread(_HL++);
  zwrite(DE++, data);
  zwaitAt(2, DE - 1, 0);
  NF = 0;
  VF = --BC != 0;
  XF = BIT((u8) (A + data), 3);
  HF = 0;
  YF = BIT((u8) (A + data), 1);
}

static void instructionLDIR(void) { Q = 1;
  instructionLDI();
  if(!BC) return;
  zwaitAt(5, DE - 1, 0);
  PC -= 2;
  WZ = PC + 1;
  XF = BIT(PC, 11);
  YF = BIT(PC, 13);
}

static void instructionNEG(void) { Q = 1;
  A = aluSUB(0, A, 0);
}

static void instructionNOP(void) { Q = 0;
}

static void instructionOR_a_irr(u16* x) { Q = 1;
  A = aluOR(A, zread(displace((*x), 5)));
}

static void instructionOR_a_n(void) { Q = 1;
  A = aluOR(A, zoperand());
}

static void instructionOR_a_r(u8* x) { Q = 1;
  A = aluOR(A, (*x));
}

static void instructionOTDR(void) { Q = 1;
  instructionOUTD();
  if(!B) return;
  zwaitAt(5, BC, 0);
  PC -= 2;
  WZ = PC + 1;
  XF = BIT(PC, 11);
  YF = BIT(PC, 13);

  if(CF && NF) {
    PF = PF == zparity(B-1 & 7);
    HF = (B & 0xf) == 0;
  }
  if(CF && !NF) {
    PF = PF == zparity(B+1 & 7);
    HF = (B & 0xf) == 0xf;
  }
  if(!CF) {
    PF = PF == zparity(B+0 & 7);
  }
}

static void instructionOTIR(void) { Q = 1;
  instructionOUTI();
  if(!B) return;
  zwaitAt(5, BC, 0);
  PC -= 2;
  WZ = PC + 1;
  XF = BIT(PC, 11);
  YF = BIT(PC, 13);

  if(CF && NF) {
    PF = PF == zparity(B-1 & 7);
    HF = (B & 0xf) == 0;
  }
  if(CF && !NF) {
    PF = PF == zparity(B+1 & 7);
    HF = (B & 0xf) == 0xf;
  }
  if(!CF) {
    PF = PF == zparity(B+0 & 7);
  }
}

static void instructionOUT_ic_r(u8* x) { Q = 0;
  r800Wait(1);
  zout(BC, (*x));
  WZ = BC + 1;
}

static void instructionOUT_ic(void) { Q = 0;
  r800Wait(1);
  if(mosfet == MOSFET_NMOS) zout(BC, 0x00);
  if(mosfet == MOSFET_CMOS) zout(BC, 0xff);
  WZ = BC + 1;
}

static void instructionOUT_in_a(void) { Q = 0;
  WZL = zoperand();
  WZH = A;
  r800Wait(1);
  zout(WZ, A);
  WZL++;
}

static void instructionOUTD(void) { Q = 1;
  zwaitAt(1, z80.ir.word, 0);
  auto data = zread(_HL--);
  B--;
  zout(BC, data);
  WZ = BC - 1;
  CF = BIT((u16) (L + data), 8);
  NF = BIT(data, 7);
  PF = zparity(L + data & 7 ^ B);
  XF = BIT(B, 3);
  HF = CF;
  YF = BIT(B, 5);
  ZF = B == 0;
  SF = BIT(B, 7);
}

static void instructionOUTI(void) { Q = 1;
  zwaitAt(1, z80.ir.word, 0);
  auto data = zread(_HL++);
  B--;
  zout(BC, data);
  WZ = BC + 1;
  CF = BIT((u16) (L + data), 8);
  NF = BIT(data, 7);
  PF = zparity(L + data & 7 ^ B);
  XF = BIT(B, 3);
  HF = CF;
  YF = BIT(B, 5);
  ZF = B == 0;
  SF = BIT(B, 7);
}

static void instructionPOP_rr(u16* x) { Q = 0;
  (*x) = zpop();
}

static void instructionPUSH_rr(u16* x) { Q = 0;
  zwaitAt(1, z80.ir.word, 1);
  zpush((*x));
}

static void instructionRES_o_irr_r(unsigned bit, u16* addr, u8* x) { Q = 0;
  auto data = zread((*addr));
  zwaitAt(1, (*addr), 1);
  zwrite((*addr), (*x) = aluRES(bit, data));
}

static void instructionRES_o_r(unsigned bit, u8* x) { Q = 0;
  (*x) = aluRES(bit, (*x));
}

static void instructionRET(void) { Q = 0;
  WZ = zpop();
  PC = WZ;
}

static void instructionRET_c(bool c) { Q = 0;
  zwaitAt(1, z80.ir.word, 0);
  if(!c) return;
  WZ = zpop();
  PC = WZ;
}

static void instructionRETI(void) { Q = 0;
  r800Wait(1);
  WZ = zpop();
  PC = WZ;
  IFF1 = IFF2;
}

static void instructionRETN(void) { Q = 0;
  r800Wait(1);
  WZ = zpop();
  PC = WZ;
  IFF1 = IFF2;
}

static void instructionRL_irr_r(u16* addr, u8* x) { Q = 1;
  auto data = zread((*addr));
  zwaitAt(1, (*addr), 1);
  zwrite((*addr), (*x) = aluRL(data));
}

static void instructionRL_r(u8* x) { Q = 1;
  (*x) = aluRL((*x));
}

static void instructionRLA(void) { Q = 1;
  bool c = BIT(A, 7);
  A = A << 1 | CF;

  CF = c;
  NF = 0;
  XF = BIT(A, 3);
  HF = 0;
  YF = BIT(A, 5);
}

static void instructionRLC_irr_r(u16* addr, u8* x) { Q = 1;
  auto data = zread((*addr));
  zwaitAt(1, (*addr), 1);
  zwrite((*addr), (*x) = aluRLC(data));
}

static void instructionRLC_r(u8* x) { Q = 1;
  (*x) = aluRLC((*x));
}

static void instructionRLCA(void) { Q = 1;
  bool c = BIT(A, 7);
  A = A << 1 | c;

  CF = c;
  NF = 0;
  XF = BIT(A, 3);
  HF = 0;
  YF = BIT(A, 5);
}

static void instructionRLD(void) { Q = 1;
  WZ = HL + 1;
  auto data = zread(HL);
  zwaitAt(4, HL, 1);
  zwrite(HL, (data << 4) | (A & 0x0f));
  A = (A & 0xf0) | (data >> 4);

  NF = 0;
  PF = zparity(A);
  XF = BIT(A, 3);
  HF = 0;
  YF = BIT(A, 5);
  ZF = A == 0;
  SF = BIT(A, 7);
}

static void instructionRR_irr_r(u16* addr, u8* x) { Q = 1;
  auto data = zread((*addr));
  zwaitAt(1, (*addr), 1);
  zwrite((*addr), (*x) = aluRR(data));
}

static void instructionRR_r(u8* x) { Q = 1;
  (*x) = aluRR((*x));
}

static void instructionRRA(void) { Q = 1;
  bool c = BIT(A, 0);
  A = CF << 7 | A >> 1;

  CF = c;
  NF = 0;
  XF = BIT(A, 3);
  HF = 0;
  YF = BIT(A, 5);
}

static void instructionRRC_irr_r(u16* addr, u8* x) { Q = 1;
  auto data = zread((*addr));
  zwaitAt(1, (*addr), 1);
  zwrite((*addr), (*x) = aluRRC(data));
}

static void instructionRRC_r(u8* x) { Q = 1;
  (*x) = aluRRC((*x));
}

static void instructionRRCA(void) { Q = 1;
  bool c = BIT(A, 0);
  A = c << 7 | A >> 1;

  CF = c;
  NF = 0;
  XF = BIT(A, 3);
  HF = 0;
  YF = BIT(A, 5);
}

static void instructionRRD(void) { Q = 1;
  WZ = HL + 1;
  auto data = zread(HL);
  zwaitAt(4, HL, 1);
  zwrite(HL, (data >> 4) | (A << 4));
  A = (A & 0xf0) | (data & 0x0f);

  NF = 0;
  PF = zparity(A);
  XF = BIT(A, 3);
  HF = 0;
  YF = BIT(A, 5);
  ZF = A == 0;
  SF = BIT(A, 7);
}

static void instructionRST_o(unsigned vector) { Q = 0;
  zwaitAt(1, z80.ir.word, 1);
  zpush(PC);
  WZ = vector << 3;
  PC = WZ;
  r800Called();
}

static void instructionSBC_a_irr(u16* x) { Q = 1;
  A = aluSUB(A, zread(displace((*x), 5)), CF);
}

static void instructionSBC_a_n(void) { Q = 1;
  A = aluSUB(A, zoperand(), CF);
}

static void instructionSBC_a_r(u8* x) { Q = 1;
  A = aluSUB(A, (*x), CF);
}

static void instructionSBC_hl_rr(u16* x) { Q = 1;
  WZ = HL + 1;
  zwaitAt(3, z80.ir.word, 0);
  auto lo = aluSUB(HL >> 0, (*x) >> 0, CF);
  zwaitAt(4, z80.ir.word, 0);
  auto hi = aluSUB(HL >> 8, (*x) >> 8, CF);
  HL = hi << 8 | lo << 0;
  ZF = HL == 0;
}

static void instructionSCF(void) {
  if(Q) XF = 0, YF = 0;
  CF = 1;
  NF = 0;
  XF = XF | BIT(A, 3);
  HF = 0;
  YF = YF | BIT(A, 5);
  Q = 1;
}

static void instructionSET_o_irr_r(unsigned bit, u16* addr, u8* x) { Q = 0;
  auto data = zread((*addr));
  zwaitAt(1, (*addr), 1);
  zwrite((*addr), (*x) = aluSET(bit, data));
}

static void instructionSET_o_r(unsigned bit, u8* x) { Q = 0;
  (*x) = aluSET(bit, (*x));
}

static void instructionSLA_irr_r(u16* addr, u8* x) { Q = 1;
  auto data = zread((*addr));
  zwaitAt(1, (*addr), 1);
  zwrite((*addr), (*x) = aluSLA(data));
}

static void instructionSLA_r(u8* x) { Q = 1;
  (*x) = aluSLA((*x));
}

static void instructionSLL_irr_r(u16* addr, u8* x) { Q = 1;
  auto data = zread((*addr));
  zwaitAt(1, (*addr), 1);
  zwrite((*addr), (*x) = aluSLL(data));
}

static void instructionSLL_r(u8* x) { Q = 1;
  (*x) = aluSLL((*x));
}

static void instructionSRA_irr_r(u16* addr, u8* x) { Q = 1;
  auto data = zread((*addr));
  zwaitAt(1, (*addr), 1);
  zwrite((*addr), (*x) = aluSRA(data));
}

static void instructionSRA_r(u8* x) { Q = 1;
  (*x) = aluSRA((*x));
}

static void instructionSRL_irr_r(u16* addr, u8* x) { Q = 1;
  auto data = zread((*addr));
  zwaitAt(1, (*addr), 1);
  zwrite((*addr), (*x) = aluSRL(data));
}

static void instructionSRL_r(u8* x) { Q = 1;
  (*x) = aluSRL((*x));
}

static void instructionSUB_a_irr(u16* x) { Q = 1;
  A = aluSUB(A, zread(displace((*x), 5)), 0);
}

static void instructionSUB_a_n(void) { Q = 1;
  A = aluSUB(A, zoperand(), 0);
}

static void instructionSUB_a_r(u8* x) { Q = 1;
  A = aluSUB(A, (*x), 0);
}

static void instructionXOR_a_irr(u16* x) { Q = 1;
  A = aluXOR(A, zread(displace((*x), 5)));
}

static void instructionXOR_a_n(void) { Q = 1;
  A = aluXOR(A, zoperand());
}

static void instructionXOR_a_r(u8* x) { Q = 1;
  A = aluXOR(A, (*x));
}

static void instructionCode(u8 code) {
	u8 _;
	(void) _;
	switch (code) {
	case 0x00: instructionNOP(); return;
	case 0x01: instructionLD_rr_nn(&BC); return;
	case 0x02: instructionLD_irr_a(&BC); return;
	case 0x03: instructionINC_rr(&BC); return;
	case 0x04: instructionINC_r(&B); return;
	case 0x05: instructionDEC_r(&B); return;
	case 0x06: instructionLD_r_n(&B); return;
	case 0x07: instructionRLCA(); return;
	case 0x08: z80PackFlags(); instructionEX_rr_rr(&AF, &AF_); z80UnpackFlags(); return;
	case 0x09: instructionADD_hl_rr(&BC); return;
	case 0x0a: instructionLD_a_irr(&BC); return;
	case 0x0b: instructionDEC_rr(&BC); return;
	case 0x0c: instructionINC_r(&C); return;
	case 0x0d: instructionDEC_r(&C); return;
	case 0x0e: instructionLD_r_n(&C); return;
	case 0x0f: instructionRRCA(); return;
	case 0x10: instructionDJNZ_e(); return;
	case 0x11: instructionLD_rr_nn(&DE); return;
	case 0x12: instructionLD_irr_a(&DE); return;
	case 0x13: instructionINC_rr(&DE); return;
	case 0x14: instructionINC_r(&D); return;
	case 0x15: instructionDEC_r(&D); return;
	case 0x16: instructionLD_r_n(&D); return;
	case 0x17: instructionRLA(); return;
	case 0x18: instructionJR_c_e(1); return;
	case 0x19: instructionADD_hl_rr(&DE); return;
	case 0x1a: instructionLD_a_irr(&DE); return;
	case 0x1b: instructionDEC_rr(&DE); return;
	case 0x1c: instructionINC_r(&E); return;
	case 0x1d: instructionDEC_r(&E); return;
	case 0x1e: instructionLD_r_n(&E); return;
	case 0x1f: instructionRRA(); return;
	case 0x20: instructionJR_c_e(ZF == 0); return;
	case 0x21: instructionLD_rr_nn(&HL); return;
	case 0x22: instructionLD_inn_rr(&HL); return;
	case 0x23: instructionINC_rr(&HL); return;
	case 0x24: instructionINC_r(&H); return;
	case 0x25: instructionDEC_r(&H); return;
	case 0x26: instructionLD_r_n(&H); return;
	case 0x27: instructionDAA(); return;
	case 0x28: instructionJR_c_e(ZF == 1); return;
	case 0x29: instructionADD_hl_rr(&HL); return;
	case 0x2a: instructionLD_rr_inn(&HL); return;
	case 0x2b: instructionDEC_rr(&HL); return;
	case 0x2c: instructionINC_r(&L); return;
	case 0x2d: instructionDEC_r(&L); return;
	case 0x2e: instructionLD_r_n(&L); return;
	case 0x2f: instructionCPL(); return;
	case 0x30: instructionJR_c_e(CF == 0); return;
	case 0x31: instructionLD_rr_nn(&SP); return;
	case 0x32: instructionLD_inn_a(); return;
	case 0x33: instructionINC_rr(&SP); return;
	case 0x34: instructionINC_irr(&HL); return;
	case 0x35: instructionDEC_irr(&HL); return;
	case 0x36: instructionLD_irr_n(&HL); return;
	case 0x37: instructionSCF(); return;
	case 0x38: instructionJR_c_e(CF == 1); return;
	case 0x39: instructionADD_hl_rr(&SP); return;
	case 0x3a: instructionLD_a_inn(); return;
	case 0x3b: instructionDEC_rr(&SP); return;
	case 0x3c: instructionINC_r(&A); return;
	case 0x3d: instructionDEC_r(&A); return;
	case 0x3e: instructionLD_r_n(&A); return;
	case 0x3f: instructionCCF(); return;
	case 0x40: instructionLD_r_r(&B, &B); return;
	case 0x41: instructionLD_r_r(&B, &C); return;
	case 0x42: instructionLD_r_r(&B, &D); return;
	case 0x43: instructionLD_r_r(&B, &E); return;
	case 0x44: instructionLD_r_r(&B, &H); return;
	case 0x45: instructionLD_r_r(&B, &L); return;
	case 0x46: instructionLD_r_irr(&B, &HL); return;
	case 0x47: instructionLD_r_r(&B, &A); return;
	case 0x48: instructionLD_r_r(&C, &B); return;
	case 0x49: instructionLD_r_r(&C, &C); return;
	case 0x4a: instructionLD_r_r(&C, &D); return;
	case 0x4b: instructionLD_r_r(&C, &E); return;
	case 0x4c: instructionLD_r_r(&C, &H); return;
	case 0x4d: instructionLD_r_r(&C, &L); return;
	case 0x4e: instructionLD_r_irr(&C, &HL); return;
	case 0x4f: instructionLD_r_r(&C, &A); return;
	case 0x50: instructionLD_r_r(&D, &B); return;
	case 0x51: instructionLD_r_r(&D, &C); return;
	case 0x52: instructionLD_r_r(&D, &D); return;
	case 0x53: instructionLD_r_r(&D, &E); return;
	case 0x54: instructionLD_r_r(&D, &H); return;
	case 0x55: instructionLD_r_r(&D, &L); return;
	case 0x56: instructionLD_r_irr(&D, &HL); return;
	case 0x57: instructionLD_r_r(&D, &A); return;
	case 0x58: instructionLD_r_r(&E, &B); return;
	case 0x59: instructionLD_r_r(&E, &C); return;
	case 0x5a: instructionLD_r_r(&E, &D); return;
	case 0x5b: instructionLD_r_r(&E, &E); return;
	case 0x5c: instructionLD_r_r(&E, &H); return;
	case 0x5d: instructionLD_r_r(&E, &L); return;
	case 0x5e: instructionLD_r_irr(&E, &HL); return;
	case 0x5f: instructionLD_r_r(&E, &A); return;
	case 0x60: instructionLD_r_r(&H, &B); return;
	case 0x61: instructionLD_r_r(&H, &C); return;
	case 0x62: instructionLD_r_r(&H, &D); return;
	case 0x63: instructionLD_r_r(&H, &E); return;
	case 0x64: instructionLD_r_r(&H, &H); return;
	case 0x65: instructionLD_r_r(&H, &L); return;
	case 0x66: instructionLD_r_irr(&_H, &HL); return;
	case 0x67: instructionLD_r_r(&H, &A); return;
	case 0x68: instructionLD_r_r(&L, &B); return;
	case 0x69: instructionLD_r_r(&L, &C); return;
	case 0x6a: instructionLD_r_r(&L, &D); return;
	case 0x6b: instructionLD_r_r(&L, &E); return;
	case 0x6c: instructionLD_r_r(&L, &H); return;
	case 0x6d: instructionLD_r_r(&L, &L); return;
	case 0x6e: instructionLD_r_irr(&_L, &HL); return;
	case 0x6f: instructionLD_r_r(&L, &A); return;
	case 0x70: instructionLD_irr_r(&HL, &B); return;
	case 0x71: instructionLD_irr_r(&HL, &C); return;
	case 0x72: instructionLD_irr_r(&HL, &D); return;
	case 0x73: instructionLD_irr_r(&HL, &E); return;
	case 0x74: instructionLD_irr_r(&HL, &_H); return;
	case 0x75: instructionLD_irr_r(&HL, &_L); return;
	case 0x76: instructionHALT(); return;
	case 0x77: instructionLD_irr_r(&HL, &A); return;
	case 0x78: instructionLD_r_r(&A, &B); return;
	case 0x79: instructionLD_r_r(&A, &C); return;
	case 0x7a: instructionLD_r_r(&A, &D); return;
	case 0x7b: instructionLD_r_r(&A, &E); return;
	case 0x7c: instructionLD_r_r(&A, &H); return;
	case 0x7d: instructionLD_r_r(&A, &L); return;
	case 0x7e: instructionLD_r_irr(&A, &HL); return;
	case 0x7f: instructionLD_r_r(&A, &A); return;
	case 0x80: instructionADD_a_r(&B); return;
	case 0x81: instructionADD_a_r(&C); return;
	case 0x82: instructionADD_a_r(&D); return;
	case 0x83: instructionADD_a_r(&E); return;
	case 0x84: instructionADD_a_r(&H); return;
	case 0x85: instructionADD_a_r(&L); return;
	case 0x86: instructionADD_a_irr(&HL); return;
	case 0x87: instructionADD_a_r(&A); return;
	case 0x88: instructionADC_a_r(&B); return;
	case 0x89: instructionADC_a_r(&C); return;
	case 0x8a: instructionADC_a_r(&D); return;
	case 0x8b: instructionADC_a_r(&E); return;
	case 0x8c: instructionADC_a_r(&H); return;
	case 0x8d: instructionADC_a_r(&L); return;
	case 0x8e: instructionADC_a_irr(&HL); return;
	case 0x8f: instructionADC_a_r(&A); return;
	case 0x90: instructionSUB_a_r(&B); return;
	case 0x91: instructionSUB_a_r(&C); return;
	case 0x92: instructionSUB_a_r(&D); return;
	case 0x93: instructionSUB_a_r(&E); return;
	case 0x94: instructionSUB_a_r(&H); return;
	case 0x95: instructionSUB_a_r(&L); return;
	case 0x96: instructionSUB_a_irr(&HL); return;
	case 0x97: instructionSUB_a_r(&A); return;
	case 0x98: instructionSBC_a_r(&B); return;
	case 0x99: instructionSBC_a_r(&C); return;
	case 0x9a: instructionSBC_a_r(&D); return;
	case 0x9b: instructionSBC_a_r(&E); return;
	case 0x9c: instructionSBC_a_r(&H); return;
	case 0x9d: instructionSBC_a_r(&L); return;
	case 0x9e: instructionSBC_a_irr(&HL); return;
	case 0x9f: instructionSBC_a_r(&A); return;
	case 0xa0: instructionAND_a_r(&B); return;
	case 0xa1: instructionAND_a_r(&C); return;
	case 0xa2: instructionAND_a_r(&D); return;
	case 0xa3: instructionAND_a_r(&E); return;
	case 0xa4: instructionAND_a_r(&H); return;
	case 0xa5: instructionAND_a_r(&L); return;
	case 0xa6: instructionAND_a_irr(&HL); return;
	case 0xa7: instructionAND_a_r(&A); return;
	case 0xa8: instructionXOR_a_r(&B); return;
	case 0xa9: instructionXOR_a_r(&C); return;
	case 0xaa: instructionXOR_a_r(&D); return;
	case 0xab: instructionXOR_a_r(&E); return;
	case 0xac: instructionXOR_a_r(&H); return;
	case 0xad: instructionXOR_a_r(&L); return;
	case 0xae: instructionXOR_a_irr(&HL); return;
	case 0xaf: instructionXOR_a_r(&A); return;
	case 0xb0: instructionOR_a_r(&B); return;
	case 0xb1: instructionOR_a_r(&C); return;
	case 0xb2: instructionOR_a_r(&D); return;
	case 0xb3: instructionOR_a_r(&E); return;
	case 0xb4: instructionOR_a_r(&H); return;
	case 0xb5: instructionOR_a_r(&L); return;
	case 0xb6: instructionOR_a_irr(&HL); return;
	case 0xb7: instructionOR_a_r(&A); return;
	case 0xb8: instructionCP_a_r(&B); return;
	case 0xb9: instructionCP_a_r(&C); return;
	case 0xba: instructionCP_a_r(&D); return;
	case 0xbb: instructionCP_a_r(&E); return;
	case 0xbc: instructionCP_a_r(&H); return;
	case 0xbd: instructionCP_a_r(&L); return;
	case 0xbe: instructionCP_a_irr(&HL); return;
	case 0xbf: instructionCP_a_r(&A); return;
	case 0xc0: instructionRET_c(ZF == 0); return;
	case 0xc1: instructionPOP_rr(&BC); return;
	case 0xc2: instructionJP_c_nn(ZF == 0); return;
	case 0xc3: instructionJP_c_nn(1); return;
	case 0xc4: instructionCALL_c_nn(ZF == 0); return;
	case 0xc5: instructionPUSH_rr(&BC); return;
	case 0xc6: instructionADD_a_n(); return;
	case 0xc7: instructionRST_o(0); return;
	case 0xc8: instructionRET_c(ZF == 1); return;
	case 0xc9: instructionRET(); return;
	case 0xca: instructionJP_c_nn(ZF == 1); return;
	case 0xcc: instructionCALL_c_nn(ZF == 1); return;
	case 0xcd: instructionCALL_c_nn(true); return;
	case 0xce: instructionADC_a_n(); return;
	case 0xcf: instructionRST_o(1); return;
	case 0xd0: instructionRET_c(CF == 0); return;
	case 0xd1: instructionPOP_rr(&DE); return;
	case 0xd2: instructionJP_c_nn(CF == 0); return;
	case 0xd3: instructionOUT_in_a(); return;
	case 0xd4: instructionCALL_c_nn(CF == 0); return;
	case 0xd5: instructionPUSH_rr(&DE); return;
	case 0xd6: instructionSUB_a_n(); return;
	case 0xd7: instructionRST_o(2); return;
	case 0xd8: instructionRET_c(CF == 1); return;
	case 0xd9: instructionEXX(); return;
	case 0xda: instructionJP_c_nn(CF == 1); return;
	case 0xdb: instructionIN_a_in(); return;
	case 0xdc: instructionCALL_c_nn(CF == 1); return;
	case 0xde: instructionSBC_a_n(); return;
	case 0xdf: instructionRST_o(3); return;
	case 0xe0: instructionRET_c(PF == 0); return;
	case 0xe1: instructionPOP_rr(&HL); return;
	case 0xe2: instructionJP_c_nn(PF == 0); return;
	case 0xe3: instructionEX_irr_rr(&SP, &HL); return;
	case 0xe4: instructionCALL_c_nn(PF == 0); return;
	case 0xe5: instructionPUSH_rr(&HL); return;
	case 0xe6: instructionAND_a_n(); return;
	case 0xe7: instructionRST_o(4); return;
	case 0xe8: instructionRET_c(PF == 1); return;
	case 0xe9: instructionJP_rr(&HL); return;
	case 0xea: instructionJP_c_nn(PF == 1); return;
	case 0xeb: instructionEX_rr_rr(&DE, &_HL); return;
	case 0xec: instructionCALL_c_nn(PF == 1); return;
	case 0xee: instructionXOR_a_n(); return;
	case 0xef: instructionRST_o(5); return;
	case 0xf0: instructionRET_c(SF == 0); return;
	case 0xf1: z80PackFlags(); instructionPOP_rr(&AF); z80UnpackFlags(); return;
	case 0xf2: instructionJP_c_nn(SF == 0); return;
	case 0xf3: instructionDI(); return;
	case 0xf4: instructionCALL_c_nn(SF == 0); return;
	case 0xf5: z80PackFlags(); instructionPUSH_rr(&AF); z80UnpackFlags(); return;
	case 0xf6: instructionOR_a_n(); return;
	case 0xf7: instructionRST_o(6); return;
	case 0xf8: instructionRET_c(SF == 1); return;
	case 0xf9: instructionLD_sp_rr(&HL); return;
	case 0xfa: instructionJP_c_nn(SF == 1); return;
	case 0xfb: instructionEI(); return;
	case 0xfc: instructionCALL_c_nn(SF == 1); return;
	case 0xfe: instructionCP_a_n(); return;
	case 0xff: instructionRST_o(7); return;
	}
}

static void instructionCBCode(u8 code) {
	u8 _;
	(void) _;
	switch (code) {
	case 0x00: instructionRLC_r(&B); return;
	case 0x01: instructionRLC_r(&C); return;
	case 0x02: instructionRLC_r(&D); return;
	case 0x03: instructionRLC_r(&E); return;
	case 0x04: instructionRLC_r(&H); return;
	case 0x05: instructionRLC_r(&L); return;
	case 0x06: instructionRLC_irr_r(&_HL, &_); return;
	case 0x07: instructionRLC_r(&A); return;
	case 0x08: instructionRRC_r(&B); return;
	case 0x09: instructionRRC_r(&C); return;
	case 0x0a: instructionRRC_r(&D); return;
	case 0x0b: instructionRRC_r(&E); return;
	case 0x0c: instructionRRC_r(&H); return;
	case 0x0d: instructionRRC_r(&L); return;
	case 0x0e: instructionRRC_irr_r(&_HL, &_); return;
	case 0x0f: instructionRRC_r(&A); return;
	case 0x10: instructionRL_r(&B); return;
	case 0x11: instructionRL_r(&C); return;
	case 0x12: instructionRL_r(&D); return;
	case 0x13: instructionRL_r(&E); return;
	case 0x14: instructionRL_r(&H); return;
	case 0x15: instructionRL_r(&L); return;
	case 0x16: instructionRL_irr_r(&_HL, &_); return;
	case 0x17: instructionRL_r(&A); return;
	case 0x18: instructionRR_r(&B); return;
	case 0x19: instructionRR_r(&C); return;
	case 0x1a: instructionRR_r(&D); return;
	case 0x1b: instructionRR_r(&E); return;
	case 0x1c: instructionRR_r(&H); return;
	case 0x1d: instructionRR_r(&L); return;
	case 0x1e: instructionRR_irr_r(&_HL, &_); return;
	case 0x1f: instructionRR_r(&A); return;
	case 0x20: instructionSLA_r(&B); return;
	case 0x21: instructionSLA_r(&C); return;
	case 0x22: instructionSLA_r(&D); return;
	case 0x23: instructionSLA_r(&E); return;
	case 0x24: instructionSLA_r(&H); return;
	case 0x25: instructionSLA_r(&L); return;
	case 0x26: instructionSLA_irr_r(&_HL, &_); return;
	case 0x27: instructionSLA_r(&A); return;
	case 0x28: instructionSRA_r(&B); return;
	case 0x29: instructionSRA_r(&C); return;
	case 0x2a: instructionSRA_r(&D); return;
	case 0x2b: instructionSRA_r(&E); return;
	case 0x2c: instructionSRA_r(&H); return;
	case 0x2d: instructionSRA_r(&L); return;
	case 0x2e: instructionSRA_irr_r(&_HL, &_); return;
	case 0x2f: instructionSRA_r(&A); return;
	case 0x30: instructionSLL_r(&B); return;
	case 0x31: instructionSLL_r(&C); return;
	case 0x32: instructionSLL_r(&D); return;
	case 0x33: instructionSLL_r(&E); return;
	case 0x34: instructionSLL_r(&H); return;
	case 0x35: instructionSLL_r(&L); return;
	case 0x36: instructionSLL_irr_r(&_HL, &_); return;
	case 0x37: instructionSLL_r(&A); return;
	case 0x38: instructionSRL_r(&B); return;
	case 0x39: instructionSRL_r(&C); return;
	case 0x3a: instructionSRL_r(&D); return;
	case 0x3b: instructionSRL_r(&E); return;
	case 0x3c: instructionSRL_r(&H); return;
	case 0x3d: instructionSRL_r(&L); return;
	case 0x3e: instructionSRL_irr_r(&_HL, &_); return;
	case 0x3f: instructionSRL_r(&A); return;
	case 0x40: instructionBIT_o_r(0, &B); return;
	case 0x41: instructionBIT_o_r(0, &C); return;
	case 0x42: instructionBIT_o_r(0, &D); return;
	case 0x43: instructionBIT_o_r(0, &E); return;
	case 0x44: instructionBIT_o_r(0, &H); return;
	case 0x45: instructionBIT_o_r(0, &L); return;
	case 0x46: instructionBIT_o_irr_r(0, &_HL, &_); return;
	case 0x47: instructionBIT_o_r(0, &A); return;
	case 0x48: instructionBIT_o_r(1, &B); return;
	case 0x49: instructionBIT_o_r(1, &C); return;
	case 0x4a: instructionBIT_o_r(1, &D); return;
	case 0x4b: instructionBIT_o_r(1, &E); return;
	case 0x4c: instructionBIT_o_r(1, &H); return;
	case 0x4d: instructionBIT_o_r(1, &L); return;
	case 0x4e: instructionBIT_o_irr_r(1, &_HL, &_); return;
	case 0x4f: instructionBIT_o_r(1, &A); return;
	case 0x50: instructionBIT_o_r(2, &B); return;
	case 0x51: instructionBIT_o_r(2, &C); return;
	case 0x52: instructionBIT_o_r(2, &D); return;
	case 0x53: instructionBIT_o_r(2, &E); return;
	case 0x54: instructionBIT_o_r(2, &H); return;
	case 0x55: instructionBIT_o_r(2, &L); return;
	case 0x56: instructionBIT_o_irr_r(2, &_HL, &_); return;
	case 0x57: instructionBIT_o_r(2, &A); return;
	case 0x58: instructionBIT_o_r(3, &B); return;
	case 0x59: instructionBIT_o_r(3, &C); return;
	case 0x5a: instructionBIT_o_r(3, &D); return;
	case 0x5b: instructionBIT_o_r(3, &E); return;
	case 0x5c: instructionBIT_o_r(3, &H); return;
	case 0x5d: instructionBIT_o_r(3, &L); return;
	case 0x5e: instructionBIT_o_irr_r(3, &_HL, &_); return;
	case 0x5f: instructionBIT_o_r(3, &A); return;
	case 0x60: instructionBIT_o_r(4, &B); return;
	case 0x61: instructionBIT_o_r(4, &C); return;
	case 0x62: instructionBIT_o_r(4, &D); return;
	case 0x63: instructionBIT_o_r(4, &E); return;
	case 0x64: instructionBIT_o_r(4, &H); return;
	case 0x65: instructionBIT_o_r(4, &L); return;
	case 0x66: instructionBIT_o_irr_r(4, &_HL, &_); return;
	case 0x67: instructionBIT_o_r(4, &A); return;
	case 0x68: instructionBIT_o_r(5, &B); return;
	case 0x69: instructionBIT_o_r(5, &C); return;
	case 0x6a: instructionBIT_o_r(5, &D); return;
	case 0x6b: instructionBIT_o_r(5, &E); return;
	case 0x6c: instructionBIT_o_r(5, &H); return;
	case 0x6d: instructionBIT_o_r(5, &L); return;
	case 0x6e: instructionBIT_o_irr_r(5, &_HL, &_); return;
	case 0x6f: instructionBIT_o_r(5, &A); return;
	case 0x70: instructionBIT_o_r(6, &B); return;
	case 0x71: instructionBIT_o_r(6, &C); return;
	case 0x72: instructionBIT_o_r(6, &D); return;
	case 0x73: instructionBIT_o_r(6, &E); return;
	case 0x74: instructionBIT_o_r(6, &H); return;
	case 0x75: instructionBIT_o_r(6, &L); return;
	case 0x76: instructionBIT_o_irr_r(6, &_HL, &_); return;
	case 0x77: instructionBIT_o_r(6, &A); return;
	case 0x78: instructionBIT_o_r(7, &B); return;
	case 0x79: instructionBIT_o_r(7, &C); return;
	case 0x7a: instructionBIT_o_r(7, &D); return;
	case 0x7b: instructionBIT_o_r(7, &E); return;
	case 0x7c: instructionBIT_o_r(7, &H); return;
	case 0x7d: instructionBIT_o_r(7, &L); return;
	case 0x7e: instructionBIT_o_irr_r(7, &_HL, &_); return;
	case 0x7f: instructionBIT_o_r(7, &A); return;
	case 0x80: instructionRES_o_r(0, &B); return;
	case 0x81: instructionRES_o_r(0, &C); return;
	case 0x82: instructionRES_o_r(0, &D); return;
	case 0x83: instructionRES_o_r(0, &E); return;
	case 0x84: instructionRES_o_r(0, &H); return;
	case 0x85: instructionRES_o_r(0, &L); return;
	case 0x86: instructionRES_o_irr_r(0, &_HL, &_); return;
	case 0x87: instructionRES_o_r(0, &A); return;
	case 0x88: instructionRES_o_r(1, &B); return;
	case 0x89: instructionRES_o_r(1, &C); return;
	case 0x8a: instructionRES_o_r(1, &D); return;
	case 0x8b: instructionRES_o_r(1, &E); return;
	case 0x8c: instructionRES_o_r(1, &H); return;
	case 0x8d: instructionRES_o_r(1, &L); return;
	case 0x8e: instructionRES_o_irr_r(1, &_HL, &_); return;
	case 0x8f: instructionRES_o_r(1, &A); return;
	case 0x90: instructionRES_o_r(2, &B); return;
	case 0x91: instructionRES_o_r(2, &C); return;
	case 0x92: instructionRES_o_r(2, &D); return;
	case 0x93: instructionRES_o_r(2, &E); return;
	case 0x94: instructionRES_o_r(2, &H); return;
	case 0x95: instructionRES_o_r(2, &L); return;
	case 0x96: instructionRES_o_irr_r(2, &_HL, &_); return;
	case 0x97: instructionRES_o_r(2, &A); return;
	case 0x98: instructionRES_o_r(3, &B); return;
	case 0x99: instructionRES_o_r(3, &C); return;
	case 0x9a: instructionRES_o_r(3, &D); return;
	case 0x9b: instructionRES_o_r(3, &E); return;
	case 0x9c: instructionRES_o_r(3, &H); return;
	case 0x9d: instructionRES_o_r(3, &L); return;
	case 0x9e: instructionRES_o_irr_r(3, &_HL, &_); return;
	case 0x9f: instructionRES_o_r(3, &A); return;
	case 0xa0: instructionRES_o_r(4, &B); return;
	case 0xa1: instructionRES_o_r(4, &C); return;
	case 0xa2: instructionRES_o_r(4, &D); return;
	case 0xa3: instructionRES_o_r(4, &E); return;
	case 0xa4: instructionRES_o_r(4, &H); return;
	case 0xa5: instructionRES_o_r(4, &L); return;
	case 0xa6: instructionRES_o_irr_r(4, &_HL, &_); return;
	case 0xa7: instructionRES_o_r(4, &A); return;
	case 0xa8: instructionRES_o_r(5, &B); return;
	case 0xa9: instructionRES_o_r(5, &C); return;
	case 0xaa: instructionRES_o_r(5, &D); return;
	case 0xab: instructionRES_o_r(5, &E); return;
	case 0xac: instructionRES_o_r(5, &H); return;
	case 0xad: instructionRES_o_r(5, &L); return;
	case 0xae: instructionRES_o_irr_r(5, &_HL, &_); return;
	case 0xaf: instructionRES_o_r(5, &A); return;
	case 0xb0: instructionRES_o_r(6, &B); return;
	case 0xb1: instructionRES_o_r(6, &C); return;
	case 0xb2: instructionRES_o_r(6, &D); return;
	case 0xb3: instructionRES_o_r(6, &E); return;
	case 0xb4: instructionRES_o_r(6, &H); return;
	case 0xb5: instructionRES_o_r(6, &L); return;
	case 0xb6: instructionRES_o_irr_r(6, &_HL, &_); return;
	case 0xb7: instructionRES_o_r(6, &A); return;
	case 0xb8: instructionRES_o_r(7, &B); return;
	case 0xb9: instructionRES_o_r(7, &C); return;
	case 0xba: instructionRES_o_r(7, &D); return;
	case 0xbb: instructionRES_o_r(7, &E); return;
	case 0xbc: instructionRES_o_r(7, &H); return;
	case 0xbd: instructionRES_o_r(7, &L); return;
	case 0xbe: instructionRES_o_irr_r(7, &_HL, &_); return;
	case 0xbf: instructionRES_o_r(7, &A); return;
	case 0xc0: instructionSET_o_r(0, &B); return;
	case 0xc1: instructionSET_o_r(0, &C); return;
	case 0xc2: instructionSET_o_r(0, &D); return;
	case 0xc3: instructionSET_o_r(0, &E); return;
	case 0xc4: instructionSET_o_r(0, &H); return;
	case 0xc5: instructionSET_o_r(0, &L); return;
	case 0xc6: instructionSET_o_irr_r(0, &_HL, &_); return;
	case 0xc7: instructionSET_o_r(0, &A); return;
	case 0xc8: instructionSET_o_r(1, &B); return;
	case 0xc9: instructionSET_o_r(1, &C); return;
	case 0xca: instructionSET_o_r(1, &D); return;
	case 0xcb: instructionSET_o_r(1, &E); return;
	case 0xcc: instructionSET_o_r(1, &H); return;
	case 0xcd: instructionSET_o_r(1, &L); return;
	case 0xce: instructionSET_o_irr_r(1, &_HL, &_); return;
	case 0xcf: instructionSET_o_r(1, &A); return;
	case 0xd0: instructionSET_o_r(2, &B); return;
	case 0xd1: instructionSET_o_r(2, &C); return;
	case 0xd2: instructionSET_o_r(2, &D); return;
	case 0xd3: instructionSET_o_r(2, &E); return;
	case 0xd4: instructionSET_o_r(2, &H); return;
	case 0xd5: instructionSET_o_r(2, &L); return;
	case 0xd6: instructionSET_o_irr_r(2, &_HL, &_); return;
	case 0xd7: instructionSET_o_r(2, &A); return;
	case 0xd8: instructionSET_o_r(3, &B); return;
	case 0xd9: instructionSET_o_r(3, &C); return;
	case 0xda: instructionSET_o_r(3, &D); return;
	case 0xdb: instructionSET_o_r(3, &E); return;
	case 0xdc: instructionSET_o_r(3, &H); return;
	case 0xdd: instructionSET_o_r(3, &L); return;
	case 0xde: instructionSET_o_irr_r(3, &_HL, &_); return;
	case 0xdf: instructionSET_o_r(3, &A); return;
	case 0xe0: instructionSET_o_r(4, &B); return;
	case 0xe1: instructionSET_o_r(4, &C); return;
	case 0xe2: instructionSET_o_r(4, &D); return;
	case 0xe3: instructionSET_o_r(4, &E); return;
	case 0xe4: instructionSET_o_r(4, &H); return;
	case 0xe5: instructionSET_o_r(4, &L); return;
	case 0xe6: instructionSET_o_irr_r(4, &_HL, &_); return;
	case 0xe7: instructionSET_o_r(4, &A); return;
	case 0xe8: instructionSET_o_r(5, &B); return;
	case 0xe9: instructionSET_o_r(5, &C); return;
	case 0xea: instructionSET_o_r(5, &D); return;
	case 0xeb: instructionSET_o_r(5, &E); return;
	case 0xec: instructionSET_o_r(5, &H); return;
	case 0xed: instructionSET_o_r(5, &L); return;
	case 0xee: instructionSET_o_irr_r(5, &_HL, &_); return;
	case 0xef: instructionSET_o_r(5, &A); return;
	case 0xf0: instructionSET_o_r(6, &B); return;
	case 0xf1: instructionSET_o_r(6, &C); return;
	case 0xf2: instructionSET_o_r(6, &D); return;
	case 0xf3: instructionSET_o_r(6, &E); return;
	case 0xf4: instructionSET_o_r(6, &H); return;
	case 0xf5: instructionSET_o_r(6, &L); return;
	case 0xf6: instructionSET_o_irr_r(6, &_HL, &_); return;
	case 0xf7: instructionSET_o_r(6, &A); return;
	case 0xf8: instructionSET_o_r(7, &B); return;
	case 0xf9: instructionSET_o_r(7, &C); return;
	case 0xfa: instructionSET_o_r(7, &D); return;
	case 0xfb: instructionSET_o_r(7, &E); return;
	case 0xfc: instructionSET_o_r(7, &H); return;
	case 0xfd: instructionSET_o_r(7, &L); return;
	case 0xfe: instructionSET_o_irr_r(7, &_HL, &_); return;
	case 0xff: instructionSET_o_r(7, &A); return;
	}
	// Undefined instructions are NOP.
	instructionNOP();
}

static void instructionCBdCode(u16 addr, u8 code) {
	u8 _;
	(void) _;
	switch (code) {
	case 0x00: instructionRLC_irr_r(&addr, &B); return;
	case 0x01: instructionRLC_irr_r(&addr, &C); return;
	case 0x02: instructionRLC_irr_r(&addr, &D); return;
	case 0x03: instructionRLC_irr_r(&addr, &E); return;
	case 0x04: instructionRLC_irr_r(&addr, &_H); return;
	case 0x05: instructionRLC_irr_r(&addr, &_L); return;
	case 0x06: instructionRLC_irr_r(&addr, &_); return;
	case 0x07: instructionRLC_irr_r(&addr, &A); return;
	case 0x08: instructionRRC_irr_r(&addr, &B); return;
	case 0x09: instructionRRC_irr_r(&addr, &C); return;
	case 0x0a: instructionRRC_irr_r(&addr, &D); return;
	case 0x0b: instructionRRC_irr_r(&addr, &E); return;
	case 0x0c: instructionRRC_irr_r(&addr, &_H); return;
	case 0x0d: instructionRRC_irr_r(&addr, &_L); return;
	case 0x0e: instructionRRC_irr_r(&addr, &_); return;
	case 0x0f: instructionRRC_irr_r(&addr, &A); return;
	case 0x10: instructionRL_irr_r(&addr, &B); return;
	case 0x11: instructionRL_irr_r(&addr, &C); return;
	case 0x12: instructionRL_irr_r(&addr, &D); return;
	case 0x13: instructionRL_irr_r(&addr, &E); return;
	case 0x14: instructionRL_irr_r(&addr, &_H); return;
	case 0x15: instructionRL_irr_r(&addr, &_L); return;
	case 0x16: instructionRL_irr_r(&addr, &_); return;
	case 0x17: instructionRL_irr_r(&addr, &A); return;
	case 0x18: instructionRR_irr_r(&addr, &B); return;
	case 0x19: instructionRR_irr_r(&addr, &C); return;
	case 0x1a: instructionRR_irr_r(&addr, &D); return;
	case 0x1b: instructionRR_irr_r(&addr, &E); return;
	case 0x1c: instructionRR_irr_r(&addr, &_H); return;
	case 0x1d: instructionRR_irr_r(&addr, &_L); return;
	case 0x1e: instructionRR_irr_r(&addr, &_); return;
	case 0x1f: instructionRR_irr_r(&addr, &A); return;
	case 0x20: instructionSLA_irr_r(&addr, &B); return;
	case 0x21: instructionSLA_irr_r(&addr, &C); return;
	case 0x22: instructionSLA_irr_r(&addr, &D); return;
	case 0x23: instructionSLA_irr_r(&addr, &E); return;
	case 0x24: instructionSLA_irr_r(&addr, &_H); return;
	case 0x25: instructionSLA_irr_r(&addr, &_L); return;
	case 0x26: instructionSLA_irr_r(&addr, &_); return;
	case 0x27: instructionSLA_irr_r(&addr, &A); return;
	case 0x28: instructionSRA_irr_r(&addr, &B); return;
	case 0x29: instructionSRA_irr_r(&addr, &C); return;
	case 0x2a: instructionSRA_irr_r(&addr, &D); return;
	case 0x2b: instructionSRA_irr_r(&addr, &E); return;
	case 0x2c: instructionSRA_irr_r(&addr, &_H); return;
	case 0x2d: instructionSRA_irr_r(&addr, &_L); return;
	case 0x2e: instructionSRA_irr_r(&addr, &_); return;
	case 0x2f: instructionSRA_irr_r(&addr, &A); return;
	case 0x30: instructionSLL_irr_r(&addr, &B); return;
	case 0x31: instructionSLL_irr_r(&addr, &C); return;
	case 0x32: instructionSLL_irr_r(&addr, &D); return;
	case 0x33: instructionSLL_irr_r(&addr, &E); return;
	case 0x34: instructionSLL_irr_r(&addr, &_H); return;
	case 0x35: instructionSLL_irr_r(&addr, &_L); return;
	case 0x36: instructionSLL_irr_r(&addr, &_); return;
	case 0x37: instructionSLL_irr_r(&addr, &A); return;
	case 0x38: instructionSRL_irr_r(&addr, &B); return;
	case 0x39: instructionSRL_irr_r(&addr, &C); return;
	case 0x3a: instructionSRL_irr_r(&addr, &D); return;
	case 0x3b: instructionSRL_irr_r(&addr, &E); return;
	case 0x3c: instructionSRL_irr_r(&addr, &_H); return;
	case 0x3d: instructionSRL_irr_r(&addr, &_L); return;
	case 0x3e: instructionSRL_irr_r(&addr, &_); return;
	case 0x3f: instructionSRL_irr_r(&addr, &A); return;
	case 0x40: instructionBIT_o_irr_r(0, &addr, &_); return;
	case 0x41: instructionBIT_o_irr_r(0, &addr, &_); return;
	case 0x42: instructionBIT_o_irr_r(0, &addr, &_); return;
	case 0x43: instructionBIT_o_irr_r(0, &addr, &_); return;
	case 0x44: instructionBIT_o_irr_r(0, &addr, &_); return;
	case 0x45: instructionBIT_o_irr_r(0, &addr, &_); return;
	case 0x46: instructionBIT_o_irr_r(0, &addr, &_); return;
	case 0x47: instructionBIT_o_irr_r(0, &addr, &_); return;
	case 0x48: instructionBIT_o_irr_r(1, &addr, &_); return;
	case 0x49: instructionBIT_o_irr_r(1, &addr, &_); return;
	case 0x4a: instructionBIT_o_irr_r(1, &addr, &_); return;
	case 0x4b: instructionBIT_o_irr_r(1, &addr, &_); return;
	case 0x4c: instructionBIT_o_irr_r(1, &addr, &_); return;
	case 0x4d: instructionBIT_o_irr_r(1, &addr, &_); return;
	case 0x4e: instructionBIT_o_irr_r(1, &addr, &_); return;
	case 0x4f: instructionBIT_o_irr_r(1, &addr, &_); return;
	case 0x50: instructionBIT_o_irr_r(2, &addr, &_); return;
	case 0x51: instructionBIT_o_irr_r(2, &addr, &_); return;
	case 0x52: instructionBIT_o_irr_r(2, &addr, &_); return;
	case 0x53: instructionBIT_o_irr_r(2, &addr, &_); return;
	case 0x54: instructionBIT_o_irr_r(2, &addr, &_); return;
	case 0x55: instructionBIT_o_irr_r(2, &addr, &_); return;
	case 0x56: instructionBIT_o_irr_r(2, &addr, &_); return;
	case 0x57: instructionBIT_o_irr_r(2, &addr, &_); return;
	case 0x58: instructionBIT_o_irr_r(3, &addr, &_); return;
	case 0x59: instructionBIT_o_irr_r(3, &addr, &_); return;
	case 0x5a: instructionBIT_o_irr_r(3, &addr, &_); return;
	case 0x5b: instructionBIT_o_irr_r(3, &addr, &_); return;
	case 0x5c: instructionBIT_o_irr_r(3, &addr, &_); return;
	case 0x5d: instructionBIT_o_irr_r(3, &addr, &_); return;
	case 0x5e: instructionBIT_o_irr_r(3, &addr, &_); return;
	case 0x5f: instructionBIT_o_irr_r(3, &addr, &_); return;
	case 0x60: instructionBIT_o_irr_r(4, &addr, &_); return;
	case 0x61: instructionBIT_o_irr_r(4, &addr, &_); return;
	case 0x62: instructionBIT_o_irr_r(4, &addr, &_); return;
	case 0x63: instructionBIT_o_irr_r(4, &addr, &_); return;
	case 0x64: instructionBIT_o_irr_r(4, &addr, &_); return;
	case 0x65: instructionBIT_o_irr_r(4, &addr, &_); return;
	case 0x66: instructionBIT_o_irr_r(4, &addr, &_); return;
	case 0x67: instructionBIT_o_irr_r(4, &addr, &_); return;
	case 0x68: instructionBIT_o_irr_r(5, &addr, &_); return;
	case 0x69: instructionBIT_o_irr_r(5, &addr, &_); return;
	case 0x6a: instructionBIT_o_irr_r(5, &addr, &_); return;
	case 0x6b: instructionBIT_o_irr_r(5, &addr, &_); return;
	case 0x6c: instructionBIT_o_irr_r(5, &addr, &_); return;
	case 0x6d: instructionBIT_o_irr_r(5, &addr, &_); return;
	case 0x6e: instructionBIT_o_irr_r(5, &addr, &_); return;
	case 0x6f: instructionBIT_o_irr_r(5, &addr, &_); return;
	case 0x70: instructionBIT_o_irr_r(6, &addr, &_); return;
	case 0x71: instructionBIT_o_irr_r(6, &addr, &_); return;
	case 0x72: instructionBIT_o_irr_r(6, &addr, &_); return;
	case 0x73: instructionBIT_o_irr_r(6, &addr, &_); return;
	case 0x74: instructionBIT_o_irr_r(6, &addr, &_); return;
	case 0x75: instructionBIT_o_irr_r(6, &addr, &_); return;
	case 0x76: instructionBIT_o_irr_r(6, &addr, &_); return;
	case 0x77: instructionBIT_o_irr_r(6, &addr, &_); return;
	case 0x78: instructionBIT_o_irr_r(7, &addr, &_); return;
	case 0x79: instructionBIT_o_irr_r(7, &addr, &_); return;
	case 0x7a: instructionBIT_o_irr_r(7, &addr, &_); return;
	case 0x7b: instructionBIT_o_irr_r(7, &addr, &_); return;
	case 0x7c: instructionBIT_o_irr_r(7, &addr, &_); return;
	case 0x7d: instructionBIT_o_irr_r(7, &addr, &_); return;
	case 0x7e: instructionBIT_o_irr_r(7, &addr, &_); return;
	case 0x7f: instructionBIT_o_irr_r(7, &addr, &_); return;
	case 0x80: instructionRES_o_irr_r(0, &addr, &B); return;
	case 0x81: instructionRES_o_irr_r(0, &addr, &C); return;
	case 0x82: instructionRES_o_irr_r(0, &addr, &D); return;
	case 0x83: instructionRES_o_irr_r(0, &addr, &E); return;
	case 0x84: instructionRES_o_irr_r(0, &addr, &_H); return;
	case 0x85: instructionRES_o_irr_r(0, &addr, &_L); return;
	case 0x86: instructionRES_o_irr_r(0, &addr, &_); return;
	case 0x87: instructionRES_o_irr_r(0, &addr, &A); return;
	case 0x88: instructionRES_o_irr_r(1, &addr, &B); return;
	case 0x89: instructionRES_o_irr_r(1, &addr, &C); return;
	case 0x8a: instructionRES_o_irr_r(1, &addr, &D); return;
	case 0x8b: instructionRES_o_irr_r(1, &addr, &E); return;
	case 0x8c: instructionRES_o_irr_r(1, &addr, &_H); return;
	case 0x8d: instructionRES_o_irr_r(1, &addr, &_L); return;
	case 0x8e: instructionRES_o_irr_r(1, &addr, &_); return;
	case 0x8f: instructionRES_o_irr_r(1, &addr, &A); return;
	case 0x90: instructionRES_o_irr_r(2, &addr, &B); return;
	case 0x91: instructionRES_o_irr_r(2, &addr, &C); return;
	case 0x92: instructionRES_o_irr_r(2, &addr, &D); return;
	case 0x93: instructionRES_o_irr_r(2, &addr, &E); return;
	case 0x94: instructionRES_o_irr_r(2, &addr, &_H); return;
	case 0x95: instructionRES_o_irr_r(2, &addr, &_L); return;
	case 0x96: instructionRES_o_irr_r(2, &addr, &_); return;
	case 0x97: instructionRES_o_irr_r(2, &addr, &A); return;
	case 0x98: instructionRES_o_irr_r(3, &addr, &B); return;
	case 0x99: instructionRES_o_irr_r(3, &addr, &C); return;
	case 0x9a: instructionRES_o_irr_r(3, &addr, &D); return;
	case 0x9b: instructionRES_o_irr_r(3, &addr, &E); return;
	case 0x9c: instructionRES_o_irr_r(3, &addr, &_H); return;
	case 0x9d: instructionRES_o_irr_r(3, &addr, &_L); return;
	case 0x9e: instructionRES_o_irr_r(3, &addr, &_); return;
	case 0x9f: instructionRES_o_irr_r(3, &addr, &A); return;
	case 0xa0: instructionRES_o_irr_r(4, &addr, &B); return;
	case 0xa1: instructionRES_o_irr_r(4, &addr, &C); return;
	case 0xa2: instructionRES_o_irr_r(4, &addr, &D); return;
	case 0xa3: instructionRES_o_irr_r(4, &addr, &E); return;
	case 0xa4: instructionRES_o_irr_r(4, &addr, &_H); return;
	case 0xa5: instructionRES_o_irr_r(4, &addr, &_L); return;
	case 0xa6: instructionRES_o_irr_r(4, &addr, &_); return;
	case 0xa7: instructionRES_o_irr_r(4, &addr, &A); return;
	case 0xa8: instructionRES_o_irr_r(5, &addr, &B); return;
	case 0xa9: instructionRES_o_irr_r(5, &addr, &C); return;
	case 0xaa: instructionRES_o_irr_r(5, &addr, &D); return;
	case 0xab: instructionRES_o_irr_r(5, &addr, &E); return;
	case 0xac: instructionRES_o_irr_r(5, &addr, &_H); return;
	case 0xad: instructionRES_o_irr_r(5, &addr, &_L); return;
	case 0xae: instructionRES_o_irr_r(5, &addr, &_); return;
	case 0xaf: instructionRES_o_irr_r(5, &addr, &A); return;
	case 0xb0: instructionRES_o_irr_r(6, &addr, &B); return;
	case 0xb1: instructionRES_o_irr_r(6, &addr, &C); return;
	case 0xb2: instructionRES_o_irr_r(6, &addr, &D); return;
	case 0xb3: instructionRES_o_irr_r(6, &addr, &E); return;
	case 0xb4: instructionRES_o_irr_r(6, &addr, &_H); return;
	case 0xb5: instructionRES_o_irr_r(6, &addr, &_L); return;
	case 0xb6: instructionRES_o_irr_r(6, &addr, &_); return;
	case 0xb7: instructionRES_o_irr_r(6, &addr, &A); return;
	case 0xb8: instructionRES_o_irr_r(7, &addr, &B); return;
	case 0xb9: instructionRES_o_irr_r(7, &addr, &C); return;
	case 0xba: instructionRES_o_irr_r(7, &addr, &D); return;
	case 0xbb: instructionRES_o_irr_r(7, &addr, &E); return;
	case 0xbc: instructionRES_o_irr_r(7, &addr, &_H); return;
	case 0xbd: instructionRES_o_irr_r(7, &addr, &_L); return;
	case 0xbe: instructionRES_o_irr_r(7, &addr, &_); return;
	case 0xbf: instructionRES_o_irr_r(7, &addr, &A); return;
	case 0xc0: instructionSET_o_irr_r(0, &addr, &B); return;
	case 0xc1: instructionSET_o_irr_r(0, &addr, &C); return;
	case 0xc2: instructionSET_o_irr_r(0, &addr, &D); return;
	case 0xc3: instructionSET_o_irr_r(0, &addr, &E); return;
	case 0xc4: instructionSET_o_irr_r(0, &addr, &_H); return;
	case 0xc5: instructionSET_o_irr_r(0, &addr, &_L); return;
	case 0xc6: instructionSET_o_irr_r(0, &addr, &_); return;
	case 0xc7: instructionSET_o_irr_r(0, &addr, &A); return;
	case 0xc8: instructionSET_o_irr_r(1, &addr, &B); return;
	case 0xc9: instructionSET_o_irr_r(1, &addr, &C); return;
	case 0xca: instructionSET_o_irr_r(1, &addr, &D); return;
	case 0xcb: instructionSET_o_irr_r(1, &addr, &E); return;
	case 0xcc: instructionSET_o_irr_r(1, &addr, &_H); return;
	case 0xcd: instructionSET_o_irr_r(1, &addr, &_L); return;
	case 0xce: instructionSET_o_irr_r(1, &addr, &_); return;
	case 0xcf: instructionSET_o_irr_r(1, &addr, &A); return;
	case 0xd0: instructionSET_o_irr_r(2, &addr, &B); return;
	case 0xd1: instructionSET_o_irr_r(2, &addr, &C); return;
	case 0xd2: instructionSET_o_irr_r(2, &addr, &D); return;
	case 0xd3: instructionSET_o_irr_r(2, &addr, &E); return;
	case 0xd4: instructionSET_o_irr_r(2, &addr, &_H); return;
	case 0xd5: instructionSET_o_irr_r(2, &addr, &_L); return;
	case 0xd6: instructionSET_o_irr_r(2, &addr, &_); return;
	case 0xd7: instructionSET_o_irr_r(2, &addr, &A); return;
	case 0xd8: instructionSET_o_irr_r(3, &addr, &B); return;
	case 0xd9: instructionSET_o_irr_r(3, &addr, &C); return;
	case 0xda: instructionSET_o_irr_r(3, &addr, &D); return;
	case 0xdb: instructionSET_o_irr_r(3, &addr, &E); return;
	case 0xdc: instructionSET_o_irr_r(3, &addr, &_H); return;
	case 0xdd: instructionSET_o_irr_r(3, &addr, &_L); return;
	case 0xde: instructionSET_o_irr_r(3, &addr, &_); return;
	case 0xdf: instructionSET_o_irr_r(3, &addr, &A); return;
	case 0xe0: instructionSET_o_irr_r(4, &addr, &B); return;
	case 0xe1: instructionSET_o_irr_r(4, &addr, &C); return;
	case 0xe2: instructionSET_o_irr_r(4, &addr, &D); return;
	case 0xe3: instructionSET_o_irr_r(4, &addr, &E); return;
	case 0xe4: instructionSET_o_irr_r(4, &addr, &_H); return;
	case 0xe5: instructionSET_o_irr_r(4, &addr, &_L); return;
	case 0xe6: instructionSET_o_irr_r(4, &addr, &_); return;
	case 0xe7: instructionSET_o_irr_r(4, &addr, &A); return;
	case 0xe8: instructionSET_o_irr_r(5, &addr, &B); return;
	case 0xe9: instructionSET_o_irr_r(5, &addr, &C); return;
	case 0xea: instructionSET_o_irr_r(5, &addr, &D); return;
	case 0xeb: instructionSET_o_irr_r(5, &addr, &E); return;
	case 0xec: instructionSET_o_irr_r(5, &addr, &_H); return;
	case 0xed: instructionSET_o_irr_r(5, &addr, &_L); return;
	case 0xee: instructionSET_o_irr_r(5, &addr, &_); return;
	case 0xef: instructionSET_o_irr_r(5, &addr, &A); return;
	case 0xf0: instructionSET_o_irr_r(6, &addr, &B); return;
	case 0xf1: instructionSET_o_irr_r(6, &addr, &C); return;
	case 0xf2: instructionSET_o_irr_r(6, &addr, &D); return;
	case 0xf3: instructionSET_o_irr_r(6, &addr, &E); return;
	case 0xf4: instructionSET_o_irr_r(6, &addr, &_H); return;
	case 0xf5: instructionSET_o_irr_r(6, &addr, &_L); return;
	case 0xf6: instructionSET_o_irr_r(6, &addr, &_); return;
	case 0xf7: instructionSET_o_irr_r(6, &addr, &A); return;
	case 0xf8: instructionSET_o_irr_r(7, &addr, &B); return;
	case 0xf9: instructionSET_o_irr_r(7, &addr, &C); return;
	case 0xfa: instructionSET_o_irr_r(7, &addr, &D); return;
	case 0xfb: instructionSET_o_irr_r(7, &addr, &E); return;
	case 0xfc: instructionSET_o_irr_r(7, &addr, &_H); return;
	case 0xfd: instructionSET_o_irr_r(7, &addr, &_L); return;
	case 0xfe: instructionSET_o_irr_r(7, &addr, &_); return;
	case 0xff: instructionSET_o_irr_r(7, &addr, &A); return;
	}
	// Undefined instructions are NOP.
	instructionNOP();
}

static void instructionEDCode(u8 code) {
	u8 _;
	(void) _;
	switch (code) {
	case 0x40: instructionIN_r_ic(&B); return;
	case 0x41: instructionOUT_ic_r(&B); return;
	case 0x42: instructionSBC_hl_rr(&BC); return;
	case 0x43: instructionLD_inn_rr(&BC); return;
	case 0x44: instructionNEG(); return;
	case 0x45: instructionRETN(); return;
	case 0x46: instructionIM_o(0); return;
	case 0x47: instructionLD_r_r1(&I, &A); return;
	case 0x48: instructionIN_r_ic(&C); return;
	case 0x49: instructionOUT_ic_r(&C); return;
	case 0x4a: instructionADC_hl_rr(&BC); return;
	case 0x4b: instructionLD_rr_inn(&BC); return;
	case 0x4c: instructionNEG(); return;
	case 0x4d: instructionRETI(); return;
	case 0x4e: instructionIM_o(0); return;
	case 0x4f: instructionLD_r_r1(&R, &A); return;
	case 0x50: instructionIN_r_ic(&D); return;
	case 0x51: instructionOUT_ic_r(&D); return;
	case 0x52: instructionSBC_hl_rr(&DE); return;
	case 0x53: instructionLD_inn_rr(&DE); return;
	case 0x54: instructionNEG(); return;
	case 0x55: instructionRETN(); return;
	case 0x56: instructionIM_o(1); return;
	case 0x57: instructionLD_r_r2(&A, &I); return;
	case 0x58: instructionIN_r_ic(&E); return;
	case 0x59: instructionOUT_ic_r(&E); return;
	case 0x5a: instructionADC_hl_rr(&DE); return;
	case 0x5b: instructionLD_rr_inn(&DE); return;
	case 0x5c: instructionNEG(); return;
	case 0x5d: instructionRETI(); return;
	case 0x5e: instructionIM_o(2); return;
	case 0x5f: instructionLD_r_r2(&A, &R); return;
	case 0x60: instructionIN_r_ic(&H); return;
	case 0x61: instructionOUT_ic_r(&H); return;
	case 0x62: instructionSBC_hl_rr(&HL); return;
	case 0x63: instructionLD_inn_rr(&HL); return;
	case 0x64: instructionNEG(); return;
	case 0x65: instructionRETN(); return;
	case 0x66: instructionIM_o(0); return;
	case 0x67: instructionRRD(); return;
	case 0x68: instructionIN_r_ic(&L); return;
	case 0x69: instructionOUT_ic_r(&L); return;
	case 0x6a: instructionADC_hl_rr(&HL); return;
	case 0x6b: instructionLD_rr_inn(&HL); return;
	case 0x6c: instructionNEG(); return;
	case 0x6d: instructionRETI(); return;
	case 0x6e: instructionIM_o(0); return;
	case 0x6f: instructionRLD(); return;
	case 0x70: instructionIN_r_ic(&_); return;
	case 0x71: instructionOUT_ic(); return;
	case 0x72: instructionSBC_hl_rr(&SP); return;
	case 0x73: instructionLD_inn_rr(&SP); return;
	case 0x74: instructionNEG(); return;
	case 0x75: instructionRETN(); return;
	case 0x76: instructionIM_o(1); return;
	case 0x77: instructionNOP(); return;
	case 0x78: instructionIN_r_ic(&A); return;
	case 0x79: instructionOUT_ic_r(&A); return;
	case 0x7a: instructionADC_hl_rr(&SP); return;
	case 0x7b: instructionLD_rr_inn(&SP); return;
	case 0x7c: instructionNEG(); return;
	case 0x7d: instructionRETI(); return;
	case 0x7e: instructionIM_o(2); return;
	case 0x7f: instructionNOP(); return;
	case 0xa0: instructionLDI(); return;
	case 0xa1: instructionCPI(); return;
	case 0xa2: instructionINI(); return;
	case 0xa3: instructionOUTI(); return;
	case 0xa8: instructionLDD(); return;
	case 0xa9: instructionCPD(); return;
	case 0xaa: instructionIND(); return;
	case 0xab: instructionOUTD(); return;
	case 0xb0: instructionLDIR(); return;
	case 0xb1: instructionCPIR(); return;
	case 0xb2: instructionINIR(); return;
	case 0xb3: instructionOTIR(); return;
	case 0xb8: instructionLDDR(); return;
	case 0xb9: instructionCPDR(); return;
	case 0xba: instructionINDR(); return;
	case 0xbb: instructionOTDR(); return;
	}
	// Undefined instructions are NOP.
	instructionNOP();
}
