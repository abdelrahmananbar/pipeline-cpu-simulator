; Stores two numbers, loads them back and
; stores their sum.
ADDI R1 R0 1024    ; first data word
ADDI R2 R0 10
SW   R2 R1 0       ; MEM[1024] = 10
ADDI R3 R0 20
SW   R3 R1 1       ; MEM[1025] = 20
LW   R4 R1 0       ; R4 = 10
LW   R5 R1 1       ; R5 = 20
ADD  R6 R4 R5      ; R6 = 30 (R5 forwarded)
SW   R6 R1 2       ; MEM[1026] = 30
