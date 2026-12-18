; Every ALU instruction, each using the
; result of the one before it. Forwarding
; resolves these back-to-back dependencies.
ADDI R1 R0 12      ; R1 = 12
ADDI R2 R0 5       ; R2 = 5
ADD  R3 R1 R2      ; R3 = 17
SUB  R4 R3 R2      ; R4 = 12
MULI R5 R4 3       ; R5 = 36
ANDI R6 R5 20      ; R6 = 4
ORI  R7 R6 9       ; R7 = 13
SLL  R8 R7 4       ; R8 = 208
SRL  R9 R8 2       ; R9 = 52
