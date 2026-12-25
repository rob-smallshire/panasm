/* patab.c: the instruction table. Generated from instructions.tsv by gentab.py; do not edit. */
#include "paint.h"

const pa_family pa_families[] = {
    {1, 1, {{"dest", KD_PC, AC_NONE, LN_NONE, 0, 0, 255}}},    /* Bcond */
    {1, 1, {{"dest", KD_PC, AC_NONE, LN_NONE, 0, 0, 255}}},    /* BR */
    {1, 1, {{"dest", KD_PC, AC_NONE, LN_NONE, 0, 0, 255}}},    /* BSR */
    {1, 1, {{"constant", KD_DISP, AC_NONE, LN_NONE, 0, 0, 255}}},    /* RET */
    {1, 1, {{"index", KD_CXP, AC_NONE, LN_NONE, 0, 0, 255}}},    /* CXP */
    {1, 1, {{"constant", KD_DISP, AC_NONE, LN_NONE, 0, 0, 255}}},    /* RXP */
    {1, 1, {{"constant", KD_DISP, AC_NONE, LN_NONE, 0, 0, 255}}},    /* RETT */
    {1, 0, {{0}}},    /* RETI */
    {1, 1, {{"reglist", KD_SAVE, AC_NONE, LN_NONE, 0, 0, 255}}},    /* SAVE */
    {1, 1, {{"reglist", KD_RESTORE, AC_NONE, LN_NONE, 0, 0, 255}}},    /* RESTORE */
    {1, 2, {{"reglist", KD_SAVE, AC_NONE, LN_NONE, 0, 0, 255}, {"constant", KD_DISP, AC_NONE, LN_NONE, 0, 0, 255}}},    /* ENTER */
    {1, 1, {{"reglist", KD_RESTORE, AC_NONE, LN_NONE, 0, 0, 255}}},    /* EXIT */
    {1, 0, {{0}}},    /* NOP */
    {1, 0, {{0}}},    /* WAIT */
    {1, 0, {{0}}},    /* DIA */
    {1, 0, {{0}}},    /* FLAG */
    {1, 0, {{0}}},    /* SVC */
    {1, 0, {{0}}},    /* BPT */
    {2, 2, {{"src", KD_QUICK, AC_NONE, LN_NONE, 7, 4, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 11, 5, 255}}},    /* ADDQi */
    {2, 2, {{"src1", KD_QUICK, AC_NONE, LN_NONE, 7, 4, 255}, {"src2", KD_GEN, AC_READ, LN_I, 11, 5, 255}}},    /* CMPQi */
    {2, 2, {{"procreg", KD_PROCREG, AC_NONE, LN_NONE, 7, 4, 255}, {"dest", KD_GEN, AC_WRITE, LN_I, 11, 5, 255}}},    /* SPRi */
    {2, 1, {{"dest", KD_GEN, AC_WRITE, LN_I, 11, 5, 255}}},    /* Scondi */
    {2, 3, {{"inc", KD_QUICK, AC_NONE, LN_NONE, 7, 4, 255}, {"index", KD_GEN, AC_RMW, LN_I, 11, 5, 255}, {"dest", KD_PC, AC_NONE, LN_NONE, 0, 0, 255}}},    /* ACBi */
    {2, 2, {{"src", KD_QUICK, AC_NONE, LN_NONE, 7, 4, 255}, {"dest", KD_GEN, AC_WRITE, LN_I, 11, 5, 255}}},    /* MOVQi */
    {2, 2, {{"procreg", KD_PROCREG, AC_NONE, LN_NONE, 7, 4, 255}, {"src", KD_GEN, AC_READ, LN_I, 11, 5, 255}}},    /* LPRi */
    {2, 1, {{"desc", KD_GEN, AC_ADDR, LN_NONE, 11, 5, 255}}},    /* CXPD */
    {2, 1, {{"src", KD_GEN, AC_READ, LN_I, 11, 5, 255}}},    /* BICPSRi */
    {2, 1, {{"dest", KD_GEN, AC_ADDR, LN_NONE, 11, 5, 255}}},    /* JUMP */
    {2, 1, {{"src", KD_GEN, AC_READ, LN_I, 11, 5, 255}}},    /* BISPSRi */
    {2, 1, {{"src", KD_GEN, AC_READ, LN_I, 11, 5, 255}}},    /* ADJSPi */
    {2, 1, {{"dest", KD_GEN, AC_ADDR, LN_NONE, 11, 5, 255}}},    /* JSR */
    {2, 1, {{"src", KD_GEN, AC_READ, LN_I, 11, 5, 255}}},    /* CASEi */
    {2, 2, {{"src", KD_GEN, AC_READ, LN_I, 11, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 6, 5, 255}}},    /* ADDi */
    {2, 2, {{"src1", KD_GEN, AC_READ, LN_I, 11, 5, 255}, {"src2", KD_GEN, AC_READ, LN_I, 6, 5, 255}}},    /* CMPi */
    {2, 2, {{"src", KD_GEN, AC_READ, LN_I, 11, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 6, 5, 255}}},    /* BICi */
    {2, 2, {{"src", KD_GEN, AC_READ, LN_I, 11, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 6, 5, 255}}},    /* ADDCi */
    {2, 2, {{"src", KD_GEN, AC_READ, LN_I, 11, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_I, 6, 5, 255}}},    /* MOVi */
    {2, 2, {{"src", KD_GEN, AC_READ, LN_I, 11, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 6, 5, 255}}},    /* ORi */
    {2, 2, {{"src", KD_GEN, AC_READ, LN_I, 11, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 6, 5, 255}}},    /* SUBi */
    {2, 2, {{"src", KD_GEN, AC_ADDR, LN_NONE, 11, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_D, 6, 5, 255}}},    /* ADDR */
    {2, 2, {{"src", KD_GEN, AC_READ, LN_I, 11, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 6, 5, 255}}},    /* ANDi */
    {2, 2, {{"src", KD_GEN, AC_READ, LN_I, 11, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 6, 5, 255}}},    /* SUBCi */
    {2, 2, {{"offset", KD_GEN, AC_READ, LN_I, 11, 5, 255}, {"base", KD_GEN, AC_REGADDR, LN_NONE, 6, 5, 255}}},    /* TBITi */
    {2, 2, {{"src", KD_GEN, AC_READ, LN_I, 11, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 6, 5, 255}}},    /* XORi */
    {3, 1, {{"options", KD_OPTIONS, AC_NONE, LN_NONE, 16, 3, 255}}},    /* MOVSi */
    {3, 1, {{"options", KD_OPTIONS, AC_NONE, LN_NONE, 16, 3, 255}}},    /* MOVST */
    {3, 1, {{"options", KD_OPTIONS, AC_NONE, LN_NONE, 16, 3, 255}}},    /* CMPSi */
    {3, 1, {{"options", KD_OPTIONS, AC_NONE, LN_NONE, 16, 3, 255}}},    /* CMPST */
    {3, 1, {{"cfglist", KD_CFGLIST, AC_NONE, LN_NONE, 15, 4, 255}}},    /* SETCFG */
    {3, 1, {{"options", KD_OPTIONS, AC_NONE, LN_NONE, 16, 3, 255}}},    /* SKPSi */
    {3, 1, {{"options", KD_OPTIONS, AC_NONE, LN_NONE, 16, 3, 255}}},    /* SKPST */
    {3, 1, {{"cfglist", KD_CFGLIST, AC_NONE, LN_NONE, 15, 4, 23}}},    /* SETCFG */
    {3, 1, {{"options", KD_BB, AC_NONE, LN_NONE, 17, 1, 15}}},    /* BBAND */
    {3, 1, {{"options", KD_BB, AC_NONE, LN_NONE, 17, 1, 15}}},    /* BBOR */
    {3, 1, {{"options", KD_BB, AC_NONE, LN_NONE, 17, 1, 15}}},    /* BBXOR */
    {3, 1, {{"options", KD_BB, AC_NONE, LN_NONE, 17, 1, 15}}},    /* BBSTOD */
    {3, 0, {{0}}},    /* BBFOR */
    {3, 0, {{0}}},    /* BITWT */
    {3, 0, {{0}}},    /* EXTBLT */
    {3, 0, {{0}}},    /* MOVMPi */
    {3, 1, {{"polarity", KD_BIT, AC_NONE, LN_NONE, 15, 1, 255}}},    /* TBITS */
    {3, 0, {{0}}},    /* SBITS */
    {3, 0, {{0}}},    /* SBITPS */
    {3, 2, {{"count", KD_GEN, AC_READ, LN_B, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 14, 5, 255}}},    /* ROTi */
    {3, 2, {{"count", KD_GEN, AC_READ, LN_B, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 14, 5, 255}}},    /* ASHi */
    {3, 2, {{"offset", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"base", KD_GEN, AC_REGADDR, LN_NONE, 14, 5, 255}}},    /* CBITi */
    {3, 2, {{"offset", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"base", KD_GEN, AC_REGADDR, LN_NONE, 14, 5, 255}}},    /* CBITIi */
    {3, 2, {{"count", KD_GEN, AC_READ, LN_B, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 14, 5, 255}}},    /* LSHi */
    {3, 2, {{"offset", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"base", KD_GEN, AC_REGADDR, LN_NONE, 14, 5, 255}}},    /* SBITi */
    {3, 2, {{"offset", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"base", KD_GEN, AC_REGADDR, LN_NONE, 14, 5, 255}}},    /* SBITIi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_I, 14, 5, 255}}},    /* NEGi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_I, 14, 5, 255}}},    /* NOTi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 14, 5, 255}}},    /* SUBPi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_I, 14, 5, 255}}},    /* ABSi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_I, 14, 5, 255}}},    /* COMi */
    {3, 2, {{"offset", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"base", KD_GEN, AC_REGADDR, LN_NONE, 14, 5, 255}}},    /* IBITi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 14, 5, 255}}},    /* ADDPi */
    {3, 3, {{"block1", KD_GEN, AC_ADDR, LN_NONE, 19, 5, 255}, {"block2", KD_GEN, AC_ADDR, LN_NONE, 14, 5, 255}, {"length", KD_MOVM, AC_NONE, LN_NONE, 0, 0, 255}}},    /* MOVMi */
    {3, 3, {{"block1", KD_GEN, AC_ADDR, LN_NONE, 19, 5, 255}, {"block2", KD_GEN, AC_ADDR, LN_NONE, 14, 5, 255}, {"length", KD_MOVM, AC_NONE, LN_NONE, 0, 0, 255}}},    /* CMPMi */
    {3, 3, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"base", KD_GEN, AC_REGADDR, LN_NONE, 14, 5, 255}, {"offset+length", KD_OFFLEN, AC_NONE, LN_NONE, 0, 0, 255}}},    /* INSSi */
    {3, 3, {{"base", KD_GEN, AC_REGADDR, LN_NONE, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_I, 14, 5, 255}, {"offset+length", KD_OFFLEN, AC_NONE, LN_NONE, 0, 0, 255}}},    /* EXTSi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_B, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_W, 14, 5, 255}}},    /* MOVXBW */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_B, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_W, 14, 5, 255}}},    /* MOVZBW */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_D, 14, 5, 255}}},    /* MOVZiD */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_D, 14, 5, 255}}},    /* MOVXiD */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 14, 5, 255}}},    /* MULi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_2I, 14, 5, 255}}},    /* MEIi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_2I, 14, 5, 255}}},    /* DEIi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 14, 5, 255}}},    /* QUOi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 14, 5, 255}}},    /* REMi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 14, 5, 255}}},    /* MODi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_I, 14, 5, 255}}},    /* DIVi */
    {3, 4, {{"offset", KD_REG, AC_NONE, LN_NONE, 11, 3, 255}, {"base", KD_GEN, AC_REGADDR, LN_NONE, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_I, 14, 5, 255}, {"length", KD_FIELD, AC_NONE, LN_NONE, 0, 0, 255}}},    /* EXTi */
    {3, 3, {{"offset", KD_REG, AC_NONE, LN_NONE, 11, 3, 255}, {"base", KD_GEN, AC_ADDR, LN_NONE, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_D, 14, 5, 255}}},    /* CVTP */
    {3, 4, {{"offset", KD_REG, AC_NONE, LN_NONE, 11, 3, 255}, {"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"base", KD_GEN, AC_REGADDR, LN_NONE, 14, 5, 255}, {"length", KD_FIELD, AC_NONE, LN_NONE, 0, 0, 255}}},    /* INSi */
    {3, 3, {{"dest", KD_REG, AC_NONE, LN_NONE, 11, 3, 255}, {"bounds", KD_GEN, AC_ADDR, LN_NONE, 19, 5, 255}, {"src", KD_GEN, AC_READ, LN_I, 14, 5, 255}}},    /* CHECKi */
    {3, 3, {{"accum", KD_REG, AC_NONE, LN_NONE, 11, 3, 255}, {"length", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"index", KD_GEN, AC_READ, LN_I, 14, 5, 255}}},    /* INDEXi */
    {3, 2, {{"base", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"offset", KD_GEN, AC_RMW, LN_B, 14, 5, 255}}},    /* FFSi */
    {3, 2, {{"src", KD_GEN, AC_ADDR, LN_NONE, 19, 5, 255}, {"dest", KD_GEN, AC_ADDR, LN_NONE, 14, 5, 255}}},    /* MOVSUi */
    {3, 2, {{"src", KD_GEN, AC_ADDR, LN_NONE, 19, 5, 255}, {"dest", KD_GEN, AC_ADDR, LN_NONE, 14, 5, 255}}},    /* MOVUSi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_I, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_f, 14, 5, 255}}},    /* MOVif */
    {3, 1, {{"src", KD_GEN, AC_READ, LN_D, 19, 5, 255}}},    /* LFSR */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_L, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_F, 14, 5, 255}}},    /* MOVLF */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_F, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_L, 14, 5, 255}}},    /* MOVFL */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_I, 14, 5, 255}}},    /* ROUNDfi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_I, 14, 5, 255}}},    /* TRUNCfi */
    {3, 1, {{"dest", KD_GEN, AC_WRITE, LN_D, 14, 5, 255}}},    /* SFSR */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_I, 14, 5, 255}}},    /* FLOORfi */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_f, 14, 5, 255}}},    /* ADDf */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_f, 14, 5, 255}}},    /* MOVf */
    {3, 2, {{"src1", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"src2", KD_GEN, AC_READ, LN_f, 14, 5, 255}}},    /* CMPf */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_f, 14, 5, 255}}},    /* SUBf */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_f, 14, 5, 255}}},    /* NEGf */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_f, 14, 5, 255}}},    /* DIVf */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_f, 14, 5, 255}}},    /* MULf */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_f, 14, 5, 255}}},    /* ABSf */
    {3, 2, {{"src1", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"src2", KD_GEN, AC_READ, LN_f, 14, 5, 255}}},    /* POLYf */
    {3, 2, {{"src1", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"src2", KD_GEN, AC_READ, LN_f, 14, 5, 255}}},    /* DOTf */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_f, 14, 5, 255}}},    /* SCALBf */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_f, 14, 5, 255}}},    /* LOGBf */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"dest", KD_GEN, AC_WRITE, LN_f, 14, 5, 255}}},    /* SQRTf */
    {3, 2, {{"src1", KD_GEN, AC_READ, LN_f, 19, 5, 255}, {"src2", KD_GEN, AC_READ, LN_f, 14, 5, 255}}},    /* MACf */
    {3, 1, {{"loc", KD_GEN, AC_ADDR, LN_NONE, 19, 5, 255}}},    /* RDVAL */
    {3, 1, {{"loc", KD_GEN, AC_ADDR, LN_NONE, 19, 5, 255}}},    /* WRVAL */
    {3, 2, {{"mmureg", KD_MMUREG, AC_NONE, LN_NONE, 15, 4, 255}, {"src", KD_GEN, AC_READ, LN_D, 19, 5, 255}}},    /* LMR */
    {3, 2, {{"mmureg", KD_MMUREG, AC_NONE, LN_NONE, 15, 4, 255}, {"dest", KD_GEN, AC_WRITE, LN_D, 19, 5, 255}}},    /* SMR */
    {3, 2, {{"options", KD_CINV, AC_NONE, LN_NONE, 15, 3, 255}, {"src", KD_GEN, AC_READ, LN_D, 19, 5, 255}}},    /* CINV */
    {3, 2, {{"src", KD_GEN, AC_READ, LN_W, 19, 5, 255}, {"dest", KD_GEN, AC_RMW, LN_D, 14, 5, 255}}},    /* MULWD */
    {3, 2, {{"src1", KD_GEN, AC_READ, LN_D, 19, 5, 255}, {"src2", KD_GEN, AC_READ, LN_D, 14, 5, 255}}},    /* CMULD */
    {3, 2, {{"src1", KD_GEN, AC_READ, LN_D, 19, 5, 255}, {"src2", KD_GEN, AC_READ, LN_D, 14, 5, 255}}},    /* CMACD */
    {3, 2, {{"src1", KD_GEN, AC_READ, LN_D, 19, 5, 255}, {"src2", KD_GEN, AC_READ, LN_D, 14, 5, 255}}},    /* MACTD */
};

const pa_insn pa_insns[] = {
    {"ABSB", 0x304EU, 73, 127, 1, 0},
    {"ABSD", 0x334EU, 73, 127, 4, 0},
    {"ABSF", 0x35BEU, 115, 127, 0, 4},
    {"ABSL", 0x34BEU, 115, 127, 0, 8},
    {"ABSW", 0x314EU, 73, 127, 2, 0},
    {"ACBB", 0x4CU, 22, 127, 1, 0},
    {"ACBD", 0x4FU, 22, 127, 4, 0},
    {"ACBW", 0x4DU, 22, 127, 2, 0},
    {"ADDB", 0x0U, 32, 127, 1, 0},
    {"ADDCB", 0x10U, 35, 127, 1, 0},
    {"ADDCD", 0x13U, 35, 127, 4, 0},
    {"ADDCW", 0x11U, 35, 127, 2, 0},
    {"ADDD", 0x3U, 32, 127, 4, 0},
    {"ADDF", 0x1BEU, 108, 127, 0, 4},
    {"ADDL", 0xBEU, 108, 127, 0, 8},
    {"ADDPB", 0x3C4EU, 76, 127, 1, 0},
    {"ADDPD", 0x3F4EU, 76, 127, 4, 0},
    {"ADDPW", 0x3D4EU, 76, 127, 2, 0},
    {"ADDQB", 0xCU, 18, 127, 1, 0},
    {"ADDQD", 0xFU, 18, 127, 4, 0},
    {"ADDQW", 0xDU, 18, 127, 2, 0},
    {"ADDR", 0x27U, 39, 127, 0, 0},
    {"ADDW", 0x1U, 32, 127, 2, 0},
    {"ADJSPB", 0x57CU, 29, 127, 1, 0},
    {"ADJSPD", 0x57FU, 29, 127, 4, 0},
    {"ADJSPW", 0x57DU, 29, 127, 2, 0},
    {"ANDB", 0x28U, 40, 127, 1, 0},
    {"ANDD", 0x2BU, 40, 127, 4, 0},
    {"ANDW", 0x29U, 40, 127, 2, 0},
    {"ASHB", 0x44EU, 64, 127, 1, 0},
    {"ASHD", 0x74EU, 64, 127, 4, 0},
    {"ASHW", 0x54EU, 64, 127, 2, 0},
    {"BBAND", 0x12B0EU, 52, 24, 0, 0},
    {"BBFOR", 0x310EU, 56, 24, 0, 0},
    {"BBOR", 0x190EU, 53, 24, 0, 0},
    {"BBSTOD", 0x110EU, 55, 24, 0, 0},
    {"BBXOR", 0x390EU, 54, 24, 0, 0},
    {"BCC", 0x3AU, 0, 127, 0, 0},
    {"BCS", 0x2AU, 0, 127, 0, 0},
    {"BEQ", 0xAU, 0, 127, 0, 0},
    {"BFC", 0x9AU, 0, 127, 0, 0},
    {"BFS", 0x8AU, 0, 127, 0, 0},
    {"BGE", 0xDAU, 0, 127, 0, 0},
    {"BGT", 0x6AU, 0, 127, 0, 0},
    {"BHI", 0x4AU, 0, 127, 0, 0},
    {"BHS", 0xBAU, 0, 127, 0, 0},
    {"BICB", 0x8U, 34, 127, 1, 0},
    {"BICD", 0xBU, 34, 127, 4, 0},
    {"BICPSRB", 0x17CU, 26, 127, 1, 0},
    {"BICPSRW", 0x17DU, 26, 127, 2, 0},
    {"BICW", 0x9U, 34, 127, 2, 0},
    {"BISPSRB", 0x37CU, 28, 127, 1, 0},
    {"BISPSRW", 0x37DU, 28, 127, 2, 0},
    {"BITWT", 0x210EU, 57, 24, 0, 0},
    {"BLE", 0x7AU, 0, 127, 0, 0},
    {"BLO", 0xAAU, 0, 127, 0, 0},
    {"BLS", 0x5AU, 0, 127, 0, 0},
    {"BLT", 0xCAU, 0, 127, 0, 0},
    {"BNE", 0x1AU, 0, 127, 0, 0},
    {"BPT", 0xF2U, 17, 127, 0, 0},
    {"BR", 0xEAU, 1, 127, 0, 0},
    {"BSR", 0x2U, 2, 127, 0, 0},
    {"BUF", 0xFAU, 0, 127, 0, 0},
    {"CASEB", 0x77CU, 31, 127, 1, 0},
    {"CASED", 0x77FU, 31, 127, 4, 0},
    {"CASEW", 0x77DU, 31, 127, 2, 0},
    {"CBITB", 0x84EU, 65, 127, 1, 0},
    {"CBITD", 0xB4EU, 65, 127, 4, 0},
    {"CBITIB", 0xC4EU, 66, 127, 1, 0},
    {"CBITID", 0xF4EU, 66, 127, 4, 0},
    {"CBITIW", 0xD4EU, 66, 127, 2, 0},
    {"CBITW", 0x94EU, 65, 127, 2, 0},
    {"CHECKB", 0xEEU, 95, 127, 1, 0},
    {"CHECKD", 0x3EEU, 95, 127, 4, 0},
    {"CHECKW", 0x1EEU, 95, 127, 2, 0},
    {"CINV", 0x271EU, 126, 100, 0, 0},
    {"CMACD", 0xB8EU, 129, 64, 0, 0},
    {"CMPB", 0x4U, 33, 127, 1, 0},
    {"CMPD", 0x7U, 33, 127, 4, 0},
    {"CMPF", 0x9BEU, 110, 127, 0, 4},
    {"CMPL", 0x8BEU, 110, 127, 0, 8},
    {"CMPMB", 0x4CEU, 78, 127, 1, 0},
    {"CMPMD", 0x7CEU, 78, 127, 4, 0},
    {"CMPMW", 0x5CEU, 78, 127, 2, 0},
    {"CMPQB", 0x1CU, 19, 127, 1, 0},
    {"CMPQD", 0x1FU, 19, 127, 4, 0},
    {"CMPQW", 0x1DU, 19, 127, 2, 0},
    {"CMPSB", 0x40EU, 46, 127, 1, 0},
    {"CMPSD", 0x70EU, 46, 127, 4, 0},
    {"CMPST", 0x840EU, 47, 127, 0, 0},
    {"CMPSW", 0x50EU, 46, 127, 2, 0},
    {"CMPW", 0x5U, 33, 127, 2, 0},
    {"CMULD", 0x78EU, 128, 64, 0, 0},
    {"COMB", 0x344EU, 74, 127, 1, 0},
    {"COMD", 0x374EU, 74, 127, 4, 0},
    {"COMW", 0x354EU, 74, 127, 2, 0},
    {"CVTP", 0x36EU, 93, 127, 0, 0},
    {"CXP", 0x22U, 4, 127, 0, 0},
    {"CXPD", 0x7FU, 25, 127, 0, 0},
    {"DEIB", 0x2CCEU, 87, 127, 1, 0},
    {"DEID", 0x2FCEU, 87, 127, 4, 0},
    {"DEIW", 0x2DCEU, 87, 127, 2, 0},
    {"DIA", 0xC2U, 14, 127, 0, 0},
    {"DIVB", 0x3CCEU, 91, 127, 1, 0},
    {"DIVD", 0x3FCEU, 91, 127, 4, 0},
    {"DIVF", 0x21BEU, 113, 127, 0, 4},
    {"DIVL", 0x20BEU, 113, 127, 0, 8},
    {"DIVW", 0x3DCEU, 91, 127, 2, 0},
    {"DOTF", 0xDFEU, 117, 126, 0, 4},
    {"DOTL", 0xCFEU, 117, 126, 0, 8},
    {"ENTER", 0x82U, 10, 127, 0, 0},
    {"EXIT", 0x92U, 11, 127, 0, 0},
    {"EXTB", 0x2EU, 92, 127, 1, 0},
    {"EXTBLT", 0x170EU, 58, 24, 0, 0},
    {"EXTD", 0x32EU, 92, 127, 4, 0},
    {"EXTSB", 0xCCEU, 80, 127, 1, 0},
    {"EXTSD", 0xFCEU, 80, 127, 4, 0},
    {"EXTSW", 0xDCEU, 80, 127, 2, 0},
    {"EXTW", 0x12EU, 92, 127, 2, 0},
    {"FFSB", 0x46EU, 97, 127, 1, 0},
    {"FFSD", 0x76EU, 97, 127, 4, 0},
    {"FFSW", 0x56EU, 97, 127, 2, 0},
    {"FLAG", 0xD2U, 15, 127, 0, 0},
    {"FLOORFB", 0x3C3EU, 107, 127, 1, 4},
    {"FLOORFD", 0x3F3EU, 107, 127, 4, 4},
    {"FLOORFW", 0x3D3EU, 107, 127, 2, 4},
    {"FLOORLB", 0x383EU, 107, 127, 1, 8},
    {"FLOORLD", 0x3B3EU, 107, 127, 4, 8},
    {"FLOORLW", 0x393EU, 107, 127, 2, 8},
    {"IBITB", 0x384EU, 75, 127, 1, 0},
    {"IBITD", 0x3B4EU, 75, 127, 4, 0},
    {"IBITW", 0x394EU, 75, 127, 2, 0},
    {"INDEXB", 0x42EU, 96, 127, 1, 0},
    {"INDEXD", 0x72EU, 96, 127, 4, 0},
    {"INDEXW", 0x52EU, 96, 127, 2, 0},
    {"INSB", 0xAEU, 94, 127, 1, 0},
    {"INSD", 0x3AEU, 94, 127, 4, 0},
    {"INSSB", 0x8CEU, 79, 127, 1, 0},
    {"INSSD", 0xBCEU, 79, 127, 4, 0},
    {"INSSW", 0x9CEU, 79, 127, 2, 0},
    {"INSW", 0x1AEU, 94, 127, 2, 0},
    {"JSR", 0x67FU, 30, 127, 0, 0},
    {"JUMP", 0x27FU, 27, 127, 0, 0},
    {"LFSR", 0xF3EU, 101, 127, 0, 0},
    {"LMR", 0xB1EU, 124, 7, 0, 0},
    {"LOGBF", 0x15FEU, 119, 126, 0, 4},
    {"LOGBL", 0x14FEU, 119, 126, 0, 8},
    {"LPRB", 0x6CU, 24, 127, 1, 0},
    {"LPRD", 0x6FU, 24, 127, 4, 0},
    {"LPRW", 0x6DU, 24, 127, 2, 0},
    {"LSHB", 0x144EU, 67, 127, 1, 0},
    {"LSHD", 0x174EU, 67, 127, 4, 0},
    {"LSHW", 0x154EU, 67, 127, 2, 0},
    {"MACF", 0x29FEU, 121, 4, 0, 4},
    {"MACL", 0x28FEU, 121, 4, 0, 8},
    {"MACTD", 0xF8EU, 130, 64, 0, 0},
    {"MEIB", 0x24CEU, 86, 127, 1, 0},
    {"MEID", 0x27CEU, 86, 127, 4, 0},
    {"MEIW", 0x25CEU, 86, 127, 2, 0},
    {"MODB", 0x38CEU, 90, 127, 1, 0},
    {"MODD", 0x3BCEU, 90, 127, 4, 0},
    {"MODW", 0x39CEU, 90, 127, 2, 0},
    {"MOVB", 0x14U, 36, 127, 1, 0},
    {"MOVBF", 0x43EU, 100, 127, 1, 4},
    {"MOVBL", 0x3EU, 100, 127, 1, 8},
    {"MOVD", 0x17U, 36, 127, 4, 0},
    {"MOVDF", 0x73EU, 100, 127, 4, 4},
    {"MOVDL", 0x33EU, 100, 127, 4, 8},
    {"MOVF", 0x5BEU, 109, 127, 0, 4},
    {"MOVFL", 0x1B3EU, 103, 127, 0, 0},
    {"MOVL", 0x4BEU, 109, 127, 0, 8},
    {"MOVLF", 0x163EU, 102, 127, 0, 0},
    {"MOVMB", 0xCEU, 77, 127, 1, 0},
    {"MOVMD", 0x3CEU, 77, 127, 4, 0},
    {"MOVMPB", 0x1C0EU, 59, 24, 1, 0},
    {"MOVMPD", 0x1F0EU, 59, 24, 4, 0},
    {"MOVMPW", 0x1D0EU, 59, 24, 2, 0},
    {"MOVMW", 0x1CEU, 77, 127, 2, 0},
    {"MOVQB", 0x5CU, 23, 127, 1, 0},
    {"MOVQD", 0x5FU, 23, 127, 4, 0},
    {"MOVQW", 0x5DU, 23, 127, 2, 0},
    {"MOVSB", 0xEU, 44, 127, 1, 0},
    {"MOVSD", 0x30EU, 44, 127, 4, 0},
    {"MOVST", 0x800EU, 45, 127, 0, 0},
    {"MOVSUB", 0xCAEU, 98, 103, 1, 0},
    {"MOVSUD", 0xFAEU, 98, 103, 4, 0},
    {"MOVSUW", 0xDAEU, 98, 103, 2, 0},
    {"MOVSW", 0x10EU, 44, 127, 2, 0},
    {"MOVUSB", 0x1CAEU, 99, 103, 1, 0},
    {"MOVUSD", 0x1FAEU, 99, 103, 4, 0},
    {"MOVUSW", 0x1DAEU, 99, 103, 2, 0},
    {"MOVW", 0x15U, 36, 127, 2, 0},
    {"MOVWF", 0x53EU, 100, 127, 2, 4},
    {"MOVWL", 0x13EU, 100, 127, 2, 8},
    {"MOVXBD", 0x1CCEU, 84, 127, 1, 0},
    {"MOVXBW", 0x10CEU, 81, 127, 0, 0},
    {"MOVXWD", 0x1DCEU, 84, 127, 2, 0},
    {"MOVZBD", 0x18CEU, 83, 127, 1, 0},
    {"MOVZBW", 0x14CEU, 82, 127, 0, 0},
    {"MOVZWD", 0x19CEU, 83, 127, 2, 0},
    {"MULB", 0x20CEU, 85, 127, 1, 0},
    {"MULD", 0x23CEU, 85, 127, 4, 0},
    {"MULF", 0x31BEU, 114, 127, 0, 4},
    {"MULL", 0x30BEU, 114, 127, 0, 8},
    {"MULW", 0x21CEU, 85, 127, 2, 0},
    {"MULWD", 0x38EU, 127, 64, 0, 0},
    {"NEGB", 0x204EU, 70, 127, 1, 0},
    {"NEGD", 0x234EU, 70, 127, 4, 0},
    {"NEGF", 0x15BEU, 112, 127, 0, 4},
    {"NEGL", 0x14BEU, 112, 127, 0, 8},
    {"NEGW", 0x214EU, 70, 127, 2, 0},
    {"NOP", 0xA2U, 12, 127, 0, 0},
    {"NOTB", 0x244EU, 71, 127, 1, 0},
    {"NOTD", 0x274EU, 71, 127, 4, 0},
    {"NOTW", 0x254EU, 71, 127, 2, 0},
    {"ORB", 0x18U, 37, 127, 1, 0},
    {"ORD", 0x1BU, 37, 127, 4, 0},
    {"ORW", 0x19U, 37, 127, 2, 0},
    {"POLYF", 0x9FEU, 116, 126, 0, 4},
    {"POLYL", 0x8FEU, 116, 126, 0, 8},
    {"QUOB", 0x30CEU, 88, 127, 1, 0},
    {"QUOD", 0x33CEU, 88, 127, 4, 0},
    {"QUOW", 0x31CEU, 88, 127, 2, 0},
    {"RDVAL", 0x31EU, 122, 7, 0, 0},
    {"REMB", 0x34CEU, 89, 127, 1, 0},
    {"REMD", 0x37CEU, 89, 127, 4, 0},
    {"REMW", 0x35CEU, 89, 127, 2, 0},
    {"RESTORE", 0x72U, 9, 127, 0, 0},
    {"RET", 0x12U, 3, 127, 0, 0},
    {"RETI", 0x52U, 7, 127, 0, 0},
    {"RETT", 0x42U, 6, 127, 0, 0},
    {"ROTB", 0x4EU, 63, 127, 1, 0},
    {"ROTD", 0x34EU, 63, 127, 4, 0},
    {"ROTW", 0x14EU, 63, 127, 2, 0},
    {"ROUNDFB", 0x243EU, 104, 127, 1, 4},
    {"ROUNDFD", 0x273EU, 104, 127, 4, 4},
    {"ROUNDFW", 0x253EU, 104, 127, 2, 4},
    {"ROUNDLB", 0x203EU, 104, 127, 1, 8},
    {"ROUNDLD", 0x233EU, 104, 127, 4, 8},
    {"ROUNDLW", 0x213EU, 104, 127, 2, 8},
    {"RXP", 0x32U, 5, 127, 0, 0},
    {"SAVE", 0x62U, 8, 127, 0, 0},
    {"SBITB", 0x184EU, 68, 127, 1, 0},
    {"SBITD", 0x1B4EU, 68, 127, 4, 0},
    {"SBITIB", 0x1C4EU, 69, 127, 1, 0},
    {"SBITID", 0x1F4EU, 69, 127, 4, 0},
    {"SBITIW", 0x1D4EU, 69, 127, 2, 0},
    {"SBITPS", 0x2F0EU, 62, 24, 0, 0},
    {"SBITS", 0x370EU, 61, 24, 0, 0},
    {"SBITW", 0x194EU, 68, 127, 2, 0},
    {"SCALBF", 0x11FEU, 118, 126, 0, 4},
    {"SCALBL", 0x10FEU, 118, 126, 0, 8},
    {"SCCB", 0x1BCU, 21, 127, 1, 0},
    {"SCCD", 0x1BFU, 21, 127, 4, 0},
    {"SCCW", 0x1BDU, 21, 127, 2, 0},
    {"SCSB", 0x13CU, 21, 127, 1, 0},
    {"SCSD", 0x13FU, 21, 127, 4, 0},
    {"SCSW", 0x13DU, 21, 127, 2, 0},
    {"SEQB", 0x3CU, 21, 127, 1, 0},
    {"SEQD", 0x3FU, 21, 127, 4, 0},
    {"SEQW", 0x3DU, 21, 127, 2, 0},
    {"SETCFG", 0xB0EU, 51, 16, 0, 0},
    {"SETCFG", 0xB0EU, 48, 127, 0, 0},
    {"SFCB", 0x4BCU, 21, 127, 1, 0},
    {"SFCD", 0x4BFU, 21, 127, 4, 0},
    {"SFCW", 0x4BDU, 21, 127, 2, 0},
    {"SFSB", 0x43CU, 21, 127, 1, 0},
    {"SFSD", 0x43FU, 21, 127, 4, 0},
    {"SFSR", 0x373EU, 106, 127, 0, 0},
    {"SFSW", 0x43DU, 21, 127, 2, 0},
    {"SGEB", 0x6BCU, 21, 127, 1, 0},
    {"SGED", 0x6BFU, 21, 127, 4, 0},
    {"SGEW", 0x6BDU, 21, 127, 2, 0},
    {"SGTB", 0x33CU, 21, 127, 1, 0},
    {"SGTD", 0x33FU, 21, 127, 4, 0},
    {"SGTW", 0x33DU, 21, 127, 2, 0},
    {"SHIB", 0x23CU, 21, 127, 1, 0},
    {"SHID", 0x23FU, 21, 127, 4, 0},
    {"SHIW", 0x23DU, 21, 127, 2, 0},
    {"SHSB", 0x5BCU, 21, 127, 1, 0},
    {"SHSD", 0x5BFU, 21, 127, 4, 0},
    {"SHSW", 0x5BDU, 21, 127, 2, 0},
    {"SKPSB", 0xC0EU, 49, 127, 1, 0},
    {"SKPSD", 0xF0EU, 49, 127, 4, 0},
    {"SKPST", 0x8C0EU, 50, 127, 0, 0},
    {"SKPSW", 0xD0EU, 49, 127, 2, 0},
    {"SLEB", 0x3BCU, 21, 127, 1, 0},
    {"SLED", 0x3BFU, 21, 127, 4, 0},
    {"SLEW", 0x3BDU, 21, 127, 2, 0},
    {"SLOB", 0x53CU, 21, 127, 1, 0},
    {"SLOD", 0x53FU, 21, 127, 4, 0},
    {"SLOW", 0x53DU, 21, 127, 2, 0},
    {"SLSB", 0x2BCU, 21, 127, 1, 0},
    {"SLSD", 0x2BFU, 21, 127, 4, 0},
    {"SLSW", 0x2BDU, 21, 127, 2, 0},
    {"SLTB", 0x63CU, 21, 127, 1, 0},
    {"SLTD", 0x63FU, 21, 127, 4, 0},
    {"SLTW", 0x63DU, 21, 127, 2, 0},
    {"SMR", 0xF1EU, 125, 7, 0, 0},
    {"SNEB", 0xBCU, 21, 127, 1, 0},
    {"SNED", 0xBFU, 21, 127, 4, 0},
    {"SNEW", 0xBDU, 21, 127, 2, 0},
    {"SPRB", 0x2CU, 20, 127, 1, 0},
    {"SPRD", 0x2FU, 20, 127, 4, 0},
    {"SPRW", 0x2DU, 20, 127, 2, 0},
    {"SQRTF", 0x5FEU, 120, 4, 0, 4},
    {"SQRTL", 0x4FEU, 120, 4, 0, 8},
    {"SUBB", 0x20U, 38, 127, 1, 0},
    {"SUBCB", 0x30U, 41, 127, 1, 0},
    {"SUBCD", 0x33U, 41, 127, 4, 0},
    {"SUBCW", 0x31U, 41, 127, 2, 0},
    {"SUBD", 0x23U, 38, 127, 4, 0},
    {"SUBF", 0x11BEU, 111, 127, 0, 4},
    {"SUBL", 0x10BEU, 111, 127, 0, 8},
    {"SUBPB", 0x2C4EU, 72, 127, 1, 0},
    {"SUBPD", 0x2F4EU, 72, 127, 4, 0},
    {"SUBPW", 0x2D4EU, 72, 127, 2, 0},
    {"SUBW", 0x21U, 38, 127, 2, 0},
    {"SUFB", 0x7BCU, 21, 127, 1, 0},
    {"SUFD", 0x7BFU, 21, 127, 4, 0},
    {"SUFW", 0x7BDU, 21, 127, 2, 0},
    {"SUTB", 0x73CU, 21, 127, 1, 0},
    {"SUTD", 0x73FU, 21, 127, 4, 0},
    {"SUTW", 0x73DU, 21, 127, 2, 0},
    {"SVC", 0xE2U, 16, 127, 0, 0},
    {"TBITB", 0x34U, 42, 127, 1, 0},
    {"TBITD", 0x37U, 42, 127, 4, 0},
    {"TBITS", 0x270EU, 60, 24, 0, 0},
    {"TBITW", 0x35U, 42, 127, 2, 0},
    {"TRUNCFB", 0x2C3EU, 105, 127, 1, 4},
    {"TRUNCFD", 0x2F3EU, 105, 127, 4, 4},
    {"TRUNCFW", 0x2D3EU, 105, 127, 2, 4},
    {"TRUNCLB", 0x283EU, 105, 127, 1, 8},
    {"TRUNCLD", 0x2B3EU, 105, 127, 4, 8},
    {"TRUNCLW", 0x293EU, 105, 127, 2, 8},
    {"WAIT", 0xB2U, 13, 127, 0, 0},
    {"WRVAL", 0x71EU, 123, 7, 0, 0},
    {"XORB", 0x38U, 43, 127, 1, 0},
    {"XORD", 0x3BU, 43, 127, 4, 0},
    {"XORW", 0x39U, 43, 127, 2, 0},
};

const int pa_ninsns = 340;
