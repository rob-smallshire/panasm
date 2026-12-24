; panos-hello.s: call Acorn's C library from assembly language, under Panos.
;
;   panasm asm panos-hello.s --format aof -o phello.aof
;
; Then, in Panos, with the object as phello-aof:
;
;   link phello c,pas
;   phello

        .program

; main(): the C library's startup code calls it.
_main:  ENTER   [], 0
        MOVD    answer, TOS             ; arguments are pushed from right to left
        ADDR    format, TOS
        CXP     _printf
        ADJSPB  -8                      ; the caller removes them
        MOVQD   0, R0
        EXIT    []
        RXP     0

format: .byte   'Hello from panasm: the answer is %d', 10, 0

        .static
        .align  4
answer: .double 42

        .exportp _main = 'main'
        .importp _printf = 'printf'
