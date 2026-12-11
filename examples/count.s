; count.s: print a greeting and count down from 9 under Pandora, then return to Pandora's * prompt.
;
;   panasm asm examples/count.s --disc count.adl --boot
;
; Then boot count.adl on a BBC Master with the 32016 second processor (SHIFT-BREAK).

        .include "pandora.inc"

        .org    H'1000                  ; load address; Pandora owns 0-H'FF
        .entry  start

start:  SVC
        .byte   OS_INLINE, message_end - message
message:
        .byte   'Hello from the NS32016', 13, 10
message_end:

        MOVD    9, R0                   ; print the digits 9 down to 1
print_digit:
        MOVD    R0, R1
        ADDD    '0', R1                 ; the character code of the digit
        SVC
        .byte   OS_WRCH
        ACBD    -1, R0, print_digit     ; R0 := R0 - 1, and loop until it reaches 0
        SVC
        .byte   OS_NEWL

        SVC
        .byte   OS_EXIT
