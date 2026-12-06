; SPLITTER.ASM -- SPLITTER reconstructed in idiomatic VMM DDK-macro source form.
;
; Recovered from the stripped LE binary by recursive-descent disassembly and re-emitted with the
; period Virtual Device DDK macros (Declare_Virtual_Device, Begin_Control_Dispatch / Control_
; Dispatch / End_Control_Dispatch, VMMcall / VxDcall <service>, BeginProc / EndProc, VxD_..._SEG) so
; it reads like Microsoft's own VxD source. It assembles through the 1996 DDK ML.EXE (COFF) with the
; stock INC32 headers. Encodings ML will not reproduce byte-for-byte (mov eAX,[disp], segment/16-bit-
; address prefixes, aam/aad, shift-by-1, self-relative call) are kept as `db` to stay byte-exact.
;
; The original source file names, comments and most internal labels are not present in a stripped LE
; image: internal routines are sub_<offset> except where a debug .SYM gives the real name. Exported
; service names and control-dispatch handler names ARE the real DDK names.

.586p
include vmm.inc
include dosmgr.inc
include ifsmgr.inc
include vnetbios.inc

IFNDEF Splitter_Device_ID
Splitter_Device_ID EQU 00498h
ENDIF
Create_Splitter_Service_Table EQU 1
Begin_Service_Table Splitter
        Splitter_Service Splitter_Service_000, LOCAL
        Splitter_Service Splitter_Service_001, LOCAL
        Splitter_Service Splitter_Service_002, LOCAL
        Splitter_Service Splitter_Service_003, LOCAL
        Splitter_Service Splitter_Service_004, LOCAL
End_Service_Table Splitter

Declare_Virtual_Device Splitter, 3, 10, Splitter_Control, 00498h, 080000000h

VxD_LOCKED_CODE_SEG
        push   ebp
        mov    ebp, esp
        mov    eax, dword ptr [ebp + 0ch]
        push   eax
        VxDcall IFSMgr_GetHeap
        pop    ecx
        test   eax, eax
        je     loc_1_0015
loc_1_0012:
        cld
        leave
        ret
loc_1_0015:
        db  08Bh, 00Dh, 0ECh, 005h, 000h, 000h
        db  066h, 083h, 039h, 000h
        jne    loc_1_0012
        VxDcall IFSMgr_FillHeapSpare
        push   dword ptr [ebp + 0ch]
        VxDcall IFSMgr_GetHeap
        pop    ecx
        cld
        leave
        ret
BeginProc sub_1_0034
        push   ebp
        mov    ebp, esp
        mov    eax, dword ptr [ebp + 8]
        push   eax
        VxDcall IFSMgr_RetHeap
        pop    eax
        cld
        xor    eax, eax
        leave
        ret
EndProc sub_1_0034
BeginProc sub_1_0047
        push   ebp
        mov    ebp, esp
        push   esi
        push   edi
        cld
        mov    edi, dword ptr [ebp + 0ch]
        mov    esi, dword ptr [ebp + 8]
        mov    ecx, dword ptr [ebp + 10h]
        repe cmpsb
        movzx  eax, byte ptr [esi - 1]
        movzx  edx, byte ptr [edi - 1]
        sub    eax, edx
        pop    edi
        pop    esi
        leave
        ret
loc_1_0066:
        VxDcall DOSMGR_Get_IndosPtr
        db  0A3h, 0ECh, 005h, 000h, 000h
        VxDcall VNETBIOS_Get_Version
        jb     loc_1_0098
        cmp    eax, 30ah
        jb     loc_1_0098
        mov    eax, 5
        mov    ecx, 2ch
        VMMcall List_Create
        jb     loc_1_0098
        db  089h, 035h, 0F0h, 005h, 000h, 000h
loc_1_0098:
        ret
Begin_Control_Dispatch Splitter
        Control_Dispatch DEVICE_INIT,           loc_1_0066
        Control_Dispatch SYS_DYNAMIC_DEVICE_INIT, loc_1_0066
End_Control_Dispatch Splitter
EndProc sub_1_0047
BeginProc sub_1_00A5
        push   esi
        push   edi
        db  08Bh, 035h, 0F0h, 005h, 000h, 000h
        VMMcall List_Get_First
        je     loc_1_00CE
loc_1_00B5:
        mov    cl, byte ptr [eax]
        cmp    byte ptr [ebx + 30h], cl
        jne    loc_1_00C6
        mov    cl, byte ptr [eax + 1]
        cmp    byte ptr [ebx + 3], cl
        jne    loc_1_00C6
        jmp    loc_1_00CE
loc_1_00C6:
        VMMcall List_Get_Next
        jne    loc_1_00B5
loc_1_00CE:
        pop    edi
        pop    esi
        ret
EndProc sub_1_00A5
BeginProc sub_1_00D1
        push   esi
        push   edi
        db  08Bh, 035h, 0F0h, 005h, 000h, 000h
        VMMcall List_Get_First
        je     loc_1_010E
loc_1_00E1:
        mov    cl, byte ptr [eax]
        cmp    byte ptr [ebx + 30h], cl
        jne    loc_1_0106
        push   eax
        push   ebx
        push   10h
        lea    ecx, [ebx + 1ah]
        push   ecx
        lea    ecx, [eax + 2]
        push   ecx
        call   sub_1_0047
        add    esp, 0ch
        mov    ecx, eax
        pop    ebx
        pop    eax
        or     ecx, ecx
        jne    loc_1_0106
        jmp    loc_1_010E
loc_1_0106:
        VMMcall List_Get_Next
        jne    loc_1_00E1
loc_1_010E:
        pop    edi
        pop    esi
        ret
EndProc sub_1_00D1
BeginProc sub_1_0111
        pushfd
        cli
        db  08Bh, 035h, 0F0h, 005h, 000h, 000h
        VMMcall List_Remove
        popfd
        push   esi
        mov    esi, dword ptr [eax + 24h]
        VMMcall List_Destroy
        mov    esi, dword ptr [eax + 1ch]
        VMMcall List_Destroy
        pop    esi
        VMMcall List_Deallocate
        ret
Splitter_Service_000:
EndProc sub_1_0111
BeginProc Splitter_Service_00
        mov    eax, 1
        clc
        ret
Splitter_Service_001:
EndProc Splitter_Service_00
BeginProc Splitter_Service_01
        push   esi
        push   edi
        call   sub_1_00D1
        or     eax, eax
        jne    near ptr loc_1_01E8
        db  08Bh, 035h, 0F0h, 005h, 000h, 000h
        VMMcall List_Allocate
        jb     loc_1_01CC
        mov    cl, byte ptr [ebx + 3]
        mov    byte ptr [eax + 1], cl
        mov    cl, byte ptr [ebx + 30h]
        mov    byte ptr [eax], cl
        sub    ecx, ecx
        mov    dword ptr [eax + 28h], ecx
        mov    dword ptr [eax + 20h], ecx
        mov    dword ptr [eax + 18h], ecx
        mov    dword ptr [eax + 14h], 1
        cmp    byte ptr [ebx + 1], 0dh
        jne    loc_1_0186
        or     dword ptr [eax + 14h], 2
loc_1_0186:
        cld
        lea    edi, [eax + 2]
        lea    esi, [ebx + 1ah]
        mov    ecx, 10h
        rep movsb
        push   eax
        mov    eax, 5
        mov    ecx, 4
        VMMcall List_Create
        pop    eax
        jb     loc_1_01D8
        mov    dword ptr [eax + 24h], esi
        push   eax
        mov    eax, 5
        VMMcall List_Create
        pop    eax
        jb     loc_1_01CF
        mov    dword ptr [eax + 1ch], esi
        db  08Bh, 035h, 0F0h, 005h, 000h, 000h
        pushfd
        cli
        VMMcall List_Attach_Tail
        popfd
loc_1_01CC:
        pop    edi
        pop    esi
        ret
loc_1_01CF:
        mov    esi, dword ptr [eax + 24h]
        VMMcall List_Destroy
loc_1_01D8:
        db  08Bh, 035h, 0F0h, 005h, 000h, 000h
        VMMcall List_Deallocate
        xor    eax, eax
        jmp    loc_1_01CC
loc_1_01E8:
        or     dword ptr [eax + 14h], 1
        jmp    loc_1_01CC
Splitter_Service_002:
EndProc Splitter_Service_01
BeginProc Splitter_Service_02
        push   esi
        push   edi
        call   sub_1_00D1
        or     eax, eax
        je     loc_1_0247
        mov    edi, eax
        btr    dword ptr [edi + 14h], 0
        jae    loc_1_0237
        mov    esi, dword ptr [edi + 24h]
loc_1_0205:
        pushfd
        cli
        VMMcall List_Remove_First
        popfd
        or     eax, eax
        je     loc_1_0237
        dec    dword ptr [edi + 28h]
        pushad
        mov    ebx, dword ptr [eax]
        mov    byte ptr [ebx + 1], 17h
        mov    byte ptr [ebx + 31h], 17h
        cmp    dword ptr [ebx + 2ch], 0
        je     loc_1_022E
        mov    eax, 17h
        db  0FFh, 053h, 02Ch
loc_1_022E:
        popad
        VMMcall List_Deallocate
        jmp    loc_1_0205
loc_1_0237:
        mov    eax, edi
        test   dword ptr [eax + 14h], 2
        jne    loc_1_024D
        call   sub_1_0111
loc_1_0247:
        VxDcall VNETBIOS_Submit
loc_1_024D:
        xor    eax, eax
        mov    byte ptr [ebx + 1], al
        mov    byte ptr [ebx + 31h], al
        pop    edi
        pop    esi
        ret
Splitter_Service_003:
EndProc Splitter_Service_02
BeginProc Splitter_Service_03
        push   esi
        db  0A3h, 0F4h, 005h, 000h, 000h
        or     eax, eax
        je     loc_1_027C
        mov    eax, 140002h
        db  0BEh, 09Fh, 002h, 000h, 000h
        VMMcall Hook_Device_Service
        jb     loc_1_0295
        db  089h, 035h, 0FCh, 005h, 000h, 000h
        jmp    loc_1_0295
loc_1_027C:
        db  083h, 03Dh, 0FCh, 005h, 000h, 000h, 000h
        je     loc_1_0295
        mov    eax, 140002h
        db  0BEh, 09Fh, 002h, 000h, 000h
        VMMcall Unhook_Device_Service
loc_1_0295:
        pop    esi
        ret
        db  0EBh, 006h, 0FFh, 025h, 000h, 006h, 000h, 000h
Splitter_Service_004:
EndProc Splitter_Service_03
BeginProc Splitter_Service_04
        push   ecx
        push   edx
        push   esi
        push   edi
        push   eax
        cld
        sub    eax, eax
        mov    al, byte ptr [ebx]
        and    eax, 0ffffff7fh
        cmp    eax, 36h
        je     loc_1_02F1
        cmp    eax, 21h
        je     near ptr loc_1_0372
        cmp    eax, 35h
        je     near ptr loc_1_0466
        cmp    eax, 31h
        je     loc_1_0310
loc_1_02CA:
        clc
        pop    eax
loc_1_02CC:
        pop    edi
        pop    esi
        pop    edx
        pop    ecx
        cld
        jb     loc_1_02E2
        db  083h, 03Dh, 0FCh, 005h, 000h, 000h, 000h
        je     loc_1_02E2
        db  0FFh, 025h, 0FCh, 005h, 000h, 000h
loc_1_02E2:
        ret
loc_1_02E3:
        sub    eax, eax
        mov    byte ptr [ebx + 1], al
        mov    byte ptr [ebx + 31h], al
        add    esp, 4
        stc
        jmp    loc_1_02CC
loc_1_02F1:
        db  0A1h, 0F4h, 005h, 000h, 000h
        or     eax, eax
        je     loc_1_02CA
        cmp    dword ptr [ebx + 2ch], eax
        je     loc_1_02CA
        push   ebx
        call   sub_1_00D1
        pop    ebx
        or     eax, eax
        je     loc_1_02CA
        or     dword ptr [eax + 14h], 2
        jmp    loc_1_02CA
loc_1_0310:
        push   ebx
        call   sub_1_00D1
        pop    ebx
        or     eax, eax
        je     loc_1_02CA
        mov    edi, eax
        btr    dword ptr [edi + 14h], 1
        jae    loc_1_0359
        mov    esi, dword ptr [edi + 1ch]
loc_1_0327:
        pushfd
        cli
        VMMcall List_Remove_First
        popfd
        or     eax, eax
        je     loc_1_0359
        pushad
        mov    ebx, dword ptr [eax]
        mov    byte ptr [ebx + 1], 17h
        mov    byte ptr [ebx + 31h], 17h
        cmp    dword ptr [ebx + 2ch], 0
        je     loc_1_034D
        mov    eax, 17h
        db  0FFh, 053h, 02Ch
loc_1_034D:
        popad
        dec    dword ptr [edi + 20h]
        VMMcall List_Deallocate
        jmp    loc_1_0327
loc_1_0359:
        mov    eax, edi
        test   dword ptr [eax + 14h], 1
        jne    near ptr loc_1_02E3
        call   sub_1_0111
        jmp    near ptr loc_1_02CA
loc_1_0372:
        push   ebx
        call   sub_1_00A5
        pop    ebx
        or     eax, eax
        je     near ptr loc_1_02CA
        mov    edi, eax
        sub    edx, edx
        db  0A1h, 0F4h, 005h, 000h, 000h
        or     eax, eax
        je     loc_1_0396
        cmp    dword ptr [ebx + 2ch], eax
        jne    loc_1_0396
        inc    edx
        jmp    loc_1_03B5
loc_1_0396:
        test   dword ptr [edi + 14h], 1
        jne    loc_1_03B5
        cmp    dword ptr [edi + 18h], 0
        jne    near ptr loc_1_02CA
        mov    eax, edi
        call   sub_1_0111
        jmp    near ptr loc_1_02CA
loc_1_03B5:
        mov    esi, dword ptr [edi + edx*8 + 1ch]
        VMMcall List_Allocate
        jb     near ptr loc_1_02CA
        mov    dword ptr [eax], ebx
        pushfd
        cli
        VMMcall List_Attach_Tail
        inc    dword ptr [edi + edx*8 + 20h]
        mov    ecx, dword ptr [edi + 18h]
        cmp    ecx, dword ptr [edi + edx*8 + 20h]
        jb     loc_1_03F0
        popfd
        mov    byte ptr [ebx + 1], 0ffh
        mov    byte ptr [ebx + 31h], 0ffh
        sub    eax, eax
        add    esp, 4
        stc
        jmp    near ptr loc_1_02CC
loc_1_03F0:
        inc    dword ptr [edi + 18h]
        popfd
        mov    esi, eax
        push   edx
        push   ebx
        mov    ecx, 40h
        add    ecx, 5adh
        push   ecx
        push   0
        db  0E8h, 0F5h, 0FBh, 0FFh, 0FFh
        add    esp, 8
        pop    ebx
        pop    edx
        or     eax, eax
        jne    loc_1_042E
        mov    eax, esi
        mov    esi, dword ptr [edi + edx*8 + 1ch]
        pushfd
        cli
        VMMcall List_Remove
        popfd
        VMMcall List_Deallocate
        jmp    near ptr loc_1_02CA
loc_1_042E:
        db  0BFh, 0E6h, 004h, 000h, 000h
        mov    dword ptr [eax + 2ch], edi
        mov    cl, byte ptr [ebx]
        mov    byte ptr [eax], cl
        or     byte ptr [eax], 80h
        db  066h, 0C7h, 040h, 008h, 0ADh, 005h
        mov    edi, eax
        add    edi, 40h
        mov    dword ptr [eax + 4], edi
        mov    cl, byte ptr [ebx + 30h]
        mov    byte ptr [eax + 30h], cl
        mov    cl, byte ptr [ebx + 3]
        mov    byte ptr [eax + 3], cl
        mov    byte ptr [ebx + 1], 0ffh
        mov    byte ptr [ebx + 31h], 0ffh
        mov    ebx, eax
        jmp    near ptr loc_1_02CA
loc_1_0466:
        sub    edx, edx
        db  0A1h, 0F4h, 005h, 000h, 000h
        or     eax, eax
        je     loc_1_0477
        cmp    dword ptr [ebx + 2ch], eax
        jne    loc_1_0477
        inc    edx
loc_1_0477:
        db  08Bh, 035h, 0F0h, 005h, 000h, 000h
        VMMcall List_Get_First
        je     near ptr loc_1_02CA
loc_1_0489:
        push   eax
        mov    esi, dword ptr [eax + edx*8 + 1ch]
        pushfd
        cli
        VMMcall List_Get_First
        je     loc_1_04D1
loc_1_0498:
        cmp    dword ptr [eax], ebx
        jne    loc_1_04C9
        VMMcall List_Remove
        popfd
        pushad
        mov    ebx, dword ptr [eax]
        mov    byte ptr [ebx + 1], 0bh
        mov    byte ptr [ebx + 31h], 0bh
        cmp    dword ptr [ebx + 2ch], 0
        je     loc_1_04BC
        mov    eax, 0bh
        db  0FFh, 053h, 02Ch
loc_1_04BC:
        popad
        VMMcall List_Deallocate
        pop    eax
        jmp    near ptr loc_1_02E3
loc_1_04C9:
        VMMcall List_Get_Next
        jne    loc_1_0498
loc_1_04D1:
        popfd
        pop    eax
        db  08Bh, 035h, 0F0h, 005h, 000h, 000h
        VMMcall List_Get_Next
        jne    loc_1_0489
        jmp    near ptr loc_1_02CA
loc_1_04E6:
        pushad
        cld
        push   ebx
        call   sub_1_00A5
        pop    ebx
        or     eax, eax
        je     near ptr loc_1_0579
        mov    edi, eax
        mov    edx, 1
loc_1_04FE:
        mov    esi, dword ptr [edi + edx*8 + 1ch]
        VMMcall List_Remove_First
        je     loc_1_0576
        dec    dword ptr [edi + edx*8 + 20h]
        push   eax
        push   edx
        push   esi
        push   edi
        mov    eax, dword ptr [eax]
        sub    ecx, ecx
        db  066h, 08Bh, 048h, 008h
        db  066h, 03Bh, 04Bh, 008h
        jge    loc_1_0532
        cmp    byte ptr [ebx + 1], 0
        jne    loc_1_052D
        mov    edx, 6
        jmp    loc_1_053D
loc_1_052D:
        mov    dl, byte ptr [ebx + 1]
        jmp    loc_1_053D
loc_1_0532:
        mov    dl, byte ptr [ebx + 1]
        db  066h, 08Bh, 04Bh, 008h
        db  066h, 089h, 048h, 008h
loc_1_053D:
        mov    edi, dword ptr [eax + 4]
        mov    esi, dword ptr [ebx + 4]
        cld
        rep movsb
        mov    ecx, 10h
        lea    edi, [eax + 0ah]
        lea    esi, [ebx + 0ah]
        cld
        rep movsb
        mov    byte ptr [eax + 1], dl
        mov    byte ptr [eax + 31h], dl
        pushad
        mov    ebx, eax
        sub    eax, eax
        cmp    dword ptr [ebx + 2ch], eax
        je     loc_1_056B
        mov    al, byte ptr [ebx + 1]
        db  0FFh, 053h, 02Ch
        cld
loc_1_056B:
        popad
        pop    edi
        pop    esi
        pop    edx
        pop    eax
        VMMcall List_Deallocate
loc_1_0576:
        dec    edx
        je     loc_1_04FE
loc_1_0579:
        dec    dword ptr [edi + 18h]
        push   ebx
        call   sub_1_0034
        add    esp, 4
        popad
        ret
        db  000h
        db  000h, 000h, 000h, 000h, 000h, 000h, 000h, 000h, 000h, 000h, 000h, 000h, 000h, 000h, 000h, 000h
loc_1_05FC:
        add    byte ptr [eax], al
        add    byte ptr [eax], al
loc_1_0600:
        add    byte ptr [eax], al
        add    byte ptr [eax], al
EndProc Splitter_Service_04
VxD_LOCKED_CODE_ENDS

        end
