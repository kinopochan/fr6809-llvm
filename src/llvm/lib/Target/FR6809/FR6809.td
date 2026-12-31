//===-- FR6809.td - Describe the FR6809 Target Machine -----*- tablegen -*-===//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// This is the top level entry point for the FR6809 target.
//===----------------------------------------------------------------------===//

//===----------------------------------------------------------------------===//
// Target-independent interfaces
//===----------------------------------------------------------------------===//

include "llvm/Target/Target.td"

//===----------------------------------------------------------------------===//
// Subtarget Features. 
//===----------------------------------------------------------------------===//
def FeatureX
 : SubtargetFeature<"ext", "ExtendedInsts", "true",
                    "Enable FR6809-X extensions">;

//===----------------------------------------------------------------------===//
// FR6809 supported processors.
//===----------------------------------------------------------------------===//
// doremi-kintex: a 4-lane fp16 SIMD unit per CPU (rtl/simd16.v in the
// doremi-kintex repo). Its operands live in the CPU's own BRAM, which is page 0
// = the direct page, so the imaginary registers themselves are the SIMD's
// registers: v4f16 rides Q0..Q7 (8 bytes), and the unit is driven by four I/O
// byte writes (VD/VA/VB = DP byte address / 2, then VOP). Assumes DP = 0 and
// logical page 0 = own BRAM (crt0's convention) and page 15 = the I/O page.
def FeatureSIMD16
 : SubtargetFeature<"simd16", "HasSIMD16", "true",
                    "doremi-kintex fp16 SIMD unit (v4f16 on Q0..Q7)">;

// doremi-kintex: the MMR's address port ($FF80-$FF87, rtl/mmr16.v). With it a pointer deref is done in place
// (write the 32-bit pointer to MADDR, read/write through [MLOG]) instead of calling the rt_derefk helpers
// (2026-11-25, sw/bench: the helper call was most of the cost). Used only together with simd16 so a
// doremi_v2 build (-simd16) keeps the helpers without having to name this feature.
def FeatureMMRPort
 : SubtargetFeature<"mmrport", "HasMMRPort", "true",
                    "doremi-kintex MMR address port: in-place pointer derefs">;

// No fp16 hardware: _Float16 and its vectors are computed in software (as float, rounded back after every operation, so the
// answers are the same; compiler-rt's __extendhfsf2 / __truncsfhf2). Without this feature they go to the machine's fp16 unit
// (rt_fp16.s / rt_fp16k.s, and simd16 for the vectors). (2027-01-01)
def FeatureSoftFP16
 : SubtargetFeature<"softfp16", "SoftFP16", "true",
                    "Compute half in software (no fp16 unit)">;

// Width of C `int` (clang only, clang/lib/Basic/Targets/FR6809.h). The backend does not look at it;
// it is declared here so that the feature string clang passes along is recognised.
def FeatureInt32
 : SubtargetFeature<"int32", "IntIs32", "true",
                    "C int is 32 bits (front end only)">;

class Proc<string Name, list<SubtargetFeature> Features>
 : Processor<Name, NoItineraries, Features>;

def : Proc<"generic",         []>;
def : Proc<"fr6809",          []>;
def : Proc<"fr6809x",         [FeatureX]>;
def : Proc<"fr6809k",         [FeatureSIMD16, FeatureMMRPort]>;   // doremi-kintex (CPU を指定しないときの既定、2026-11-23)
def : Proc<"fr6809v2",        []>;                // doremi_v2 (SIMD なし)。v2 で組むときは明示する

//===----------------------------------------------------------------------===//
// Register File Description
//===----------------------------------------------------------------------===//

include "FR6809RegisterInfo.td"

//===----------------------------------------------------------------------===//
// Calling Convention Description
//===----------------------------------------------------------------------===//

include "FR6809CallingConv.td"

//===----------------------------------------------------------------------===//
// Instruction Descriptions
//===----------------------------------------------------------------------===//

include "FR6809InstrInfo.td"

defm : RemapAllTargetPseudoPointerOperands<GR16>;

def FR6809InstrInfo : InstrInfo;

//===---------------------------------------------------------------------===//
// Assembly Printers
//===---------------------------------------------------------------------===//

def FR6809AsmWriter : AsmWriter {
  string AsmWriterClassName = "InstPrinter";
}

//===---------------------------------------------------------------------===//
// Assembly Parsers
//===---------------------------------------------------------------------===//

def FR6809AsmParser : AsmParser {
  let AllowDuplicateRegisterNames = 1;
  let ShouldEmitMatchRegisterAltName = 1;
}

//===----------------------------------------------------------------------===//
// Target Declaration
//===----------------------------------------------------------------------===//

def FR6809 : Target {
  let InstructionSet = FR6809InstrInfo;
  let AssemblyParsers = [FR6809AsmParser];
}

