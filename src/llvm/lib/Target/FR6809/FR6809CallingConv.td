//==- FR6809CallingConv.td - Calling Conventions for FR6809 -*- tablegen -*-==//
//
// Part of the LLVM Project, under the Apache License v2.0 with LLVM Exceptions.
// See https://llvm.org/LICENSE.txt for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
//
//===----------------------------------------------------------------------===//
// This describes the calling conventions for FR6809 architecture.
//===----------------------------------------------------------------------===//

//===----------------------------------------------------------------------===//
// FR6809 Return Value Calling Convention
//===----------------------------------------------------------------------===//
// Return values travel in the imaginary registers (like arguments), not the
// real D/B accumulators: the real accumulators are not members of any register
// class, so a CopyFromReg of a call result through them confuses the scheduler.
// Returning through R0/P0 keeps everything in the allocatable VM register file.
def RetCC_FR6809 : CallingConv<[
  // i8 in the low byte of R0.
  CCIfType<[i8],  CCAssignToReg<[R0_lo]>>,
  // i16 / half in R0.
  CCIfType<[i16], CCAssignToReg<[R0]>>,
  CCIfType<[f16], CCAssignToReg<[R0]>>,
  // i32 (a flat physical pointer) in the P0 pointer carrier.
  CCIfType<[i32], CCAssignToReg<[P0]>>,
  // i64 (long) in the Q0 carrier.
  CCIfType<[i64], CCAssignToReg<[Q0]>>,
  // v4f16 (doremi-kintex fp16 SIMD) in Q0 too.
  CCIfType<[v4f16], CCAssignToReg<[Q0]>>,
  // i128 in the O0 carrier.
  CCIfType<[i128], CCAssignToReg<[O0]>>
]>;

//===----------------------------------------------------------------------===//
// Callee-saved registers.
//
// The imaginary register file (R0..R31, shared DP region) is split into
// caller-saved R0..R15 (clobbered by a call) and callee-saved R16..R31 (a
// callee that uses one saves it to its stack frame). This is the conventional
// caller/callee-saved model -- preserving an imaginary register just copies its
// DP slot to/from the hardware stack, so recursion/reentrancy hold. The real
// Y and U index registers are callee-saved too (U drops out when it is the
// frame pointer, saved by the prologue instead).
//===----------------------------------------------------------------------===//
def CSR    : CalleeSavedRegs<(add (sequence "R%u", 16, 31), Y, U)>;
def CSR_FP : CalleeSavedRegs<(add (sequence "R%u", 16, 31), Y)>;

//===----------------------------------------------------------------------===//
// FR6809 Argument Calling Conventions
//===----------------------------------------------------------------------===//
def CC_FR6809_AssignStack : CallingConv<[
  // Pass by value if the byval attribute is given
  CCIfByVal<CCPassByVal<2, 2>>,

  // Promote i8 arguments to i16.
  CCIfType<[i8], CCPromoteToType<i16>>,

  // Integer values get stored in stack slots that are 2 bytes in
  // size and 2-byte aligned.
  CCIfType<[i16], CCAssignToStack<2, 2>>,

  // i32 / i64 spill to the stack as 4/8-byte, 2-byte-aligned slots (reached
  // when the register file is exhausted, e.g. a pointer arg after two longs).
  CCIfType<[i32], CCAssignToStack<4, 2>>,
  CCIfType<[i64], CCAssignToStack<8, 2>>,
  CCIfType<[v4f16], CCAssignToStack<8, 2>>,
  CCIfType<[i128], CCAssignToStack<16, 2>>
]>;

