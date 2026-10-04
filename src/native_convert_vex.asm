; AVX1/VEX128 BT.709 row-pair kernel. All SIMD arithmetic is 128-bit.
%ifidn __OUTPUT_FORMAT__,macho64
bits 64
default rel
%define A rdi
%define B rsi
%define YA rdx
%define YB rcx
%define YW [rel yweights]
%define UW [rel uweights]
%define VW [rel vweights]
%define ROUNDY [rel roundy]
%define OFFSETY [rel offsety]
%define ROUNDUV [rel rounduv]
%define OFFSETUV [rel offsetuv]
%else
bits 32
%define A eax
%define B edx
%define YA esi
%define YB edi
%define YW [ebp + yweights - _tr_native_vex_row.pc]
%define UW [ebp + uweights - _tr_native_vex_row.pc]
%define VW [ebp + vweights - _tr_native_vex_row.pc]
%define ROUNDY [ebp + roundy - _tr_native_vex_row.pc]
%define OFFSETY [ebp + offsety - _tr_native_vex_row.pc]
%define ROUNDUV [ebp + rounduv - _tr_native_vex_row.pc]
%define OFFSETUV [ebp + offsetuv - _tr_native_vex_row.pc]
%endif

; Two expanded BGRA pixels -> two weighted sums duplicated in xmm4.
%macro DOT2 2
    vpmaddwd xmm4, %1, %2
    vpshufd xmm5, xmm4, 0xb1
    vpaddd xmm4, xmm4, xmm5
    vpshufd xmm4, xmm4, 0x88
%endmacro

%macro LUMA4 3
    DOT2 %1, YW
    vmovdqa xmm6, xmm4
    DOT2 %2, YW
    vpunpcklqdq xmm6, xmm6, xmm4
    vpaddd xmm6, xmm6, ROUNDY
    vpsrld xmm6, xmm6, 14
    vpaddd xmm6, xmm6, OFFSETY
    vpackssdw xmm6, xmm6, xmm7
    vpackuswb xmm6, xmm6, xmm7
    vmovd [%3], xmm6
%endmacro

; xmm0/1 contain replicated 2x2 component sums, each at most1020.
%macro CHROMA2 1
    DOT2 xmm0, %1
    vmovdqa xmm6, xmm4
    DOT2 xmm1, %1
    vpunpckldq xmm6, xmm6, xmm4
    vpaddd xmm6, xmm6, ROUNDUV
    vpsrad xmm6, xmm6, 16
    vpaddd xmm6, xmm6, OFFSETUV
    vpackssdw xmm6, xmm6, xmm7
    vpackuswb xmm6, xmm6, xmm7
%endmacro

section .text
global _tr_native_vex_row
align 16
_tr_native_vex_row:
    vzeroupper
%ifidn __OUTPUT_FORMAT__,macho64
    mov r10d, [rsp + 8]
%else
    push ebp
    push ebx
    push esi
    push edi
    sub esp, 8
    mov eax, [esp + 28]
    mov edx, [esp + 32]
    mov esi, [esp + 36]
    mov edi, [esp + 40]
    mov ecx, [esp + 44]
    mov [esp], ecx
    mov ecx, [esp + 48]
    mov [esp + 4], ecx
    mov ebx, [esp + 52]
    call .pc
.pc:
    pop ebp
%endif
    vpxor xmm7, xmm7, xmm7
.loop:
    vmovdqu xmm4, [A]
    vpunpcklbw xmm0, xmm4, xmm7
    vpunpckhbw xmm1, xmm4, xmm7
    vmovdqu xmm4, [B]
    vpunpcklbw xmm2, xmm4, xmm7
    vpunpckhbw xmm3, xmm4, xmm7
    LUMA4 xmm0, xmm1, YA
    LUMA4 xmm2, xmm3, YB
    vpaddw xmm0, xmm0, xmm2
    vpaddw xmm1, xmm1, xmm3
    vpshufd xmm2, xmm0, 0x4e
    vpaddw xmm0, xmm0, xmm2
    vpshufd xmm2, xmm1, 0x4e
    vpaddw xmm1, xmm1, xmm2
    CHROMA2 UW
%ifidn __OUTPUT_FORMAT__,macho64
    vpextrw word [r8], xmm6, 0
%else
    mov ecx, [esp]
    vpextrw word [ecx], xmm6, 0
%endif
    CHROMA2 VW
%ifidn __OUTPUT_FORMAT__,macho64
    vpextrw word [r9], xmm6, 0
    add r8, 2
    add r9, 2
    add A, 16
    add B, 16
    add YA, 4
    add YB, 4
    sub r10d, 4
%else
    mov ecx, [esp + 4]
    vpextrw word [ecx], xmm6, 0
    add dword [esp], 2
    add dword [esp + 4], 2
    add A, 16
    add B, 16
    add YA, 4
    add YB, 4
    sub ebx, 4
%endif
    jnz .loop
    vzeroupper
%ifidn __OUTPUT_FORMAT__,macho32
    add esp, 8
    pop edi
    pop esi
    pop ebx
    pop ebp
%endif
    ret

; Test helpers: register15 is unused by the64-bit row kernel.
global _tr_native_vex_dirty_upper
_tr_native_vex_dirty_upper:
%ifidn __OUTPUT_FORMAT__,macho64
    vxorps ymm15, ymm15, ymm15
    vcmpps ymm15, ymm15, ymm15, 0
%else
    vxorps ymm6, ymm6, ymm6
    vcmpps ymm6, ymm6, ymm6, 0
%endif
    ret

global _tr_native_vex_upper_is_zero
_tr_native_vex_upper_is_zero:
%ifidn __OUTPUT_FORMAT__,macho64
    vextractf128 xmm15, ymm15, 1
    vmovmskps eax, xmm15
%else
    vextractf128 xmm6, ymm6, 1
    vmovmskps eax, xmm6
%endif
    test eax, eax
    sete al
    movzx eax, al
    vzeroupper
    ret

align 16
yweights: dw 1016, 10064, 2991, 0, 1016, 10064, 2991, 0
uweights: dw 7196, -5547, -1649, 0, 7196, -5547, -1649, 0
vweights: dw -660, -6536, 7196, 0, -660, -6536, 7196, 0
roundy: times 4 dd 8192
offsety: times 4 dd 16
rounduv: times 4 dd 32768
offsetuv: times 4 dd 128
