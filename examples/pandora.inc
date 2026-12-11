; pandora.inc: system call numbers of Acorn's Pandora V2.00 second-processor ROM.
;
; A system call is SVC followed by a byte holding the call number. Pandora resumes execution
; after that byte (or, for OS_INLINE, after the string that follows it). Arguments go in R1
; to R7; for OS_BYTE, R1, R2 and R3 stand for the 6502's A, X and Y. Registers and flags are
; preserved unless a call returns something. A failure comes back with the F flag set and
; the error number in R1. Data a call is given must be in supervisor space.
;
;         SVC
;         .byte   OS_WRCH         ; write the character in R1
;
; Names and numbers are Acorn's, from the Pandora Definition (Issue B, 1984), and agree with
; the V2.00 ROM's dispatch table (ns32k-research, docs/analysis/pandora-definition-1984.md).

OS_INDIR:       .equ    0       ; the call number is in R0
OS_WRCH:        .equ    1       ; write the character in R1
OS_STRING:      .equ    2       ; write a string
OS_ASCI:        .equ    3       ; write the character in R1, CR as LF CR
OS_NEWL:        .equ    4       ; write LF CR (V2.00; the definition says the newline string)
OS_RDCH:        .equ    5       ; read a character
OS_BYTE:        .equ    6       ; OSBYTE, R1 = A, R2 = X, R3 = Y
OS_WORD:        .equ    7       ; OSWORD, R1 = A, R2 = control block
OS_CLI:         .equ    8       ; run a * command
OS_FILE:        .equ    10      ; OSFILE
OS_FIND:        .equ    11      ; open or close a file
OS_ARGS:        .equ    12      ; read or write an open file's attributes
OS_BGET:        .equ    13      ; read a byte from a file
OS_BPUT:        .equ    14      ; write a byte to a file
OS_GBPB:        .equ    15      ; read or write bytes of a file
OS_EXIT:        .equ    17      ; return to the current language or the * prompt
OS_DEBUG:       .equ    18      ; named but not described; disabled in V2.00
OS_ESCAPE:      .equ    20      ; read the escape flag
OS_INLINE:      .equ    21      ; write the string that follows: a length byte, then the text
OS_HANDLER:     .equ    30      ; set an event handler
OS_ERROR:       .equ    31      ; read the last error
OS_SVR:         .equ    32      ; enter supervisor mode
OS_ABORT:       .equ    33      ; jump through the abort vector
OS_SETVDT:      .equ    40      ; set the virtual dispatch table (trap handlers); supervisor mode only
OS_SPLIT:       .equ    50      ; named but not described
OS_ENTRY:       .equ    51      ; set the BREAK entry address
OS_VERSION:     .equ    52      ; read Pandora's version
OS_SETVDU:      .equ    53      ; install a VDU handler in the BBC
OS_CONFIG:      .equ    54      ; read the hardware switches
OS_PRIV:        .equ    55      ; control which calls Pandora handles
OS_NOLOAD:      .equ    56      ; allow or forbid LOAD and RUN from OS_CLI
OS_CONTROL:     .equ    57      ; enable or disable events 251-255
