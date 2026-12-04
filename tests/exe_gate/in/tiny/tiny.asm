bits 16
org 0x100
start:
    mov ah, 9
    mov dx, msg
    int 0x21
    mov ax, 0x4c00
    int 0x21
msg: db "hi", 13, 10, "$"
