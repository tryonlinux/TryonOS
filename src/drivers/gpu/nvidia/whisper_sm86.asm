; whisper_sm86.asm - whisper's matrix multiply on the NVIDIA GPU (Ampere, SM86) at 16 bits
;
; Y[B, M] = W[M, K] . X[B, K]^T, with W in 16-bit floats as whisper's model files hold them,
; X in 32-bit floats (rounded to 16 bits on the way in, as whisper.cpp does), sums in 32 bits.
;
; Built from llm.asm's tensor-core GEMM (Alexey Fateev, MIT): its setup, its activation
; packing, its 64x64 HMMA.16816.F32 tile and its epilogue are used unchanged, through its
; macros. The one new part is where the weights come from: the Q4_K kernel unpacks 4-bit
; weights into 16 bits; here each thread just loads its 16 weights (32 bytes) as they are.
;
;   grid = (M / 64, ceil(B / 64)), block = 128, regs = 128, shmem = 0x4000
;   c0[0x160] u64 Y_va      [B, ldY] f32
;   c0[0x168] u64 W_va      [M, K] f16 (rows W_row_stride bytes apart)
;   c0[0x170] u64 X_va      [B, K] f32
;   c0[0x178] u64 state_va  ([+16] = u32 B)
;   c0[0x180] u32 M         (a multiple of 64)
;   c0[0x184] u32 K         (a multiple of 32)
;   c0[0x188] u32 W_row_stride (K * 2)
;   c0[0x18c] u32 add_res   (0: Y = W.X; else Y += W.X)
;   c0[0x190] u32 ldY       (0: M)
;   c0[0x194] u32 swizzle   (0)

bits 64
default rel

%include "sass_sm86.inc"
%include "sass_q4k_ext.inc"

; (the constants llm.asm's Q4_K file defines before its prefill kernels, which come along)
%define F32_ZERO                0x00000000
%define F32_ONE                 0x3f800000
%define F32_MAGIC_B0            0x4b000000
%define F32_NEG_MAGIC_B0        0xcb000000
%define F32_MAGIC_B0H           0x49000000
%define F32_NEG_MAGIC_B0H       0xc9000000
%define F32_MAGIC_B1            0x47000000
%define F32_NEG_MAGIC_B1        0xc7000000
%define F32_MAGIC_B1H           0x45000000
%define F32_NEG_MAGIC_B1H       0xc5000000
%define F32_NEG_MAGIC_B0_M32    0xcb000020
%define F32_NEG_MAGIC_B1_M32    0xc7002000
%define I32_MAGIC_S8_BIAS       0x4b000080
%define F32_NEG_MAGIC_S8_BIAS   0xcb000080
%define Q4K_BLOCK_BYTES 144
%define Q6K_BLOCK_BYTES 210

section .rodata

; Pad to the next 256-byte boundary with NOPs (llm.asm's macros use it between kernels)
%macro S_Q4K_PAD_256 0
    %rep 16
        %if (($ - whisper_kernels_start) & 255) != 0
            S_NOP CTRL_YLD(0)
        %endif
    %endrep
%endmacro
global whisper_kernels_start
global whisper_kernels_end
global k_gemm_f16_hmma

align 256
whisper_kernels_start:

; llm.asm's macros (and its Q4_K / Q6_K GEMMs, which whisper doesn't use)
%include "kernels_q4k_prefill_sm86.asm"

; This thread's 16 weights of the next 32 columns: row m_row, columns half*16 .. +15
%macro F16_LOAD_W 0
    S_LDG_E_128         R48, R108, 0,  CTRL_WR(0, 1)
    S_LDG_E_128         R52, R108, 16, CTRL_WR(0, 2)
%endmacro

; ... into the shared-memory stage at offset %1, where the HMMA tile reads A (wait bar 0)
%macro F16_STORE_W 1
    S_STS_128           R100, %1, R48, CTRL_RD_WAIT(5, 1, 1)
    S_STS_128           R101, %1, R52, CTRL_RD(5, 2)
%endmacro

; One 32-column step: multiply the stage at %1 while loading the next step, then
; put the next step into the stage at %2. Leaves for the epilogue after the last step.
%macro F16_STEP 2
    S_IADD3_I           R110, R110, 1, RZ, CTRL_ALU(6)
    S_ISETP_U32_R       CMP_LT, P4, R110, R111, CTRL_YLD(13)    ; P4: there is a next step
    S_BRA               %%no_load, PRED_NP4, CTRL_ALU(5)
    F16_LOAD_W
    KQ_LOAD_X
%%no_load:
    EMIT_HMMA_64x64_BK32_DB %1
    S_BRA               .f16_epilogue, PRED_NP4, CTRL_ALU(5)
    F16_STORE_W %2
    EMIT_PACK_STORE_X16 16, %2
    S_IMAD_WIDE_U32_I   R104, R112, 128, R104, CTRL_WAIT(32, 1) ; X += 32 floats
    S_IMAD_WIDE_U32_I   R108, R112, 64, R108, CTRL_ALU(6)       ; W += 32 halves
    S_BAR_SYNC          CTRL_ALU(6)
%endmacro

%assign KQ_WIDE 0
align 256
k_gemm_f16_hmma:
    ; R104 = X row pointer, R106 = W row pointer, R14 = half, R15 = K, R112 = 1, P0 = row < B
    EMIT_GEMM_64x64_COMMON_SETUP

    S_SHL_I             R20, R14, 5, CTRL_ALU(6)                ; half * 16 halves * 2 bytes
    S_IMAD_WIDE_U32_I   R108, R20, 1, R106, CTRL_ALU(1)         ; this thread's weights
    S_SHF_R_U32_I       R111, R15, 5, CTRL_ALU(1)               ; steps = K / 32
    S_MOV_I             R110, 0, CTRL_ALU(6)                    ; step

    ; The first step into stage 0
    F16_LOAD_W
    KQ_LOAD_X
    F16_STORE_W 0
    EMIT_PACK_STORE_X16 16, 0
    S_IMAD_WIDE_U32_I   R104, R112, 128, R104, CTRL_WAIT(32, 1)
    S_IMAD_WIDE_U32_I   R108, R112, 64, R108, CTRL_ALU(6)
    S_BAR_SYNC          CTRL_ALU(6)

.f16_lp:
    F16_STEP 0, 0x2000
    F16_STEP 0x2000, 0
    S_BRA               .f16_lp, PRED_PT, CTRL_ALU(5)

.f16_epilogue:
    EMIT_GEMM_64x64_EPILOGUE f16
    S_END_KERNEL
    S_Q4K_PAD_256

whisper_kernels_end:
