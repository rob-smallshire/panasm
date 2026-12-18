; hello.s: the smallest complete program. Print "Hello, panasm!" and return to Pandora.
;
;   panasm asm examples/hello.s --disc hello.ssd --boot
;
; Boot hello.ssd on a BBC Micro or Master with the Acorn 32016 second processor
; (SHIFT-BREAK), or type RUN HELLO or HELLO at Pandora's * prompt. Pandora sends the
; command to the BBC, whose command interpreter skips any further stars, so *RUN HELLO
; and *HELLO work too.
;
; Each SVC is a call to Pandora, with the call number in the byte after it. Pandora
; sends the characters through the Tube to the BBC, whose MOS prints them.

        .include "pandora.inc"

        .org    H'1000                  ; load address; Pandora owns H'0-H'FF
        .entry  start

start:  SVC                             ; write the counted string that follows
        .byte   OS_INLINE, message_end - message
message:
        .byte   'Hello, panasm!'
message_end:

        SVC                             ; write a newline (LF, CR)
        .byte   OS_NEWL

        SVC                             ; back to the * prompt
        .byte   OS_EXIT
