; Deterministic 2-word entry trampolines at 0x3E7000 for V6.17 binary hooks.
;   0x3E7000: LB _bms_scib_init          (Hook 1: replaces fn_3DA2F0 ptr in fn_3DA3AE)
;   0x3E7002: LB _bms_timer1_hook        (Hook 2: replaces LCR 0x3DC093 in fn_3E0FE5)
;   0x3E7004: LB _bms_comms_hook         (Hook 3: replaces LCR 0x3DAC6B in fn_3DADD6)
;   0x3E7006: LB _bms_menu_save_hook     (Hook 4: replaces LCR 0x3DC348 in FUN_003dbd4e)
;   0x3E7008: LB _bms_menu_draw_hook     (Hook 5: replaces LCR 0x3DD68E in fn_3DD39B)
;   0x3E700A: LB _relay_eval_hook        (Hook 6: replaces stock dry-contact at 0x3DCCCD)
;   0x3E700C: LB _relay_menu_read_hook   (Hook 7: replaces LCR 0x3DC116 callers)
;   0x3E700E: LB _relay_menu_step_hook   (Hook 8: replaces LCR 0x3DBC26 callers)
;   0x3E7010: LB _modbus_persist_hook    (Hook 9: replaces LCR 0x3DFADB in fn_3DA171)
;   0x3E7012: LB _fan_eval_hook          (Hook 10: replaces LCR 0x3E161A at 0x3E1964)

        .ref _bms_scib_init
        .ref _bms_timer1_hook
        .ref _bms_comms_hook
        .ref _bms_menu_save_hook
        .ref _bms_menu_draw_hook
        .ref _relay_eval_hook
        .ref _relay_menu_read_hook
        .ref _relay_menu_step_hook
        .ref _modbus_persist_hook
        .ref _fan_eval_hook

        .sect ".bms_entry"
        .global _bms_entry_table
_bms_entry_table:
        LB      _bms_scib_init          ; 0x3E7000 (2 words)
        LB      _bms_timer1_hook        ; 0x3E7002 (2 words)
        LB      _bms_comms_hook         ; 0x3E7004 (2 words)
        LB      _bms_menu_save_hook     ; 0x3E7006 (2 words)
        LB      _bms_menu_draw_hook     ; 0x3E7008 (2 words)
        LB      _relay_eval_hook        ; 0x3E700A (2 words)
        LB      _relay_menu_read_hook   ; 0x3E700C (2 words)
        LB      _relay_menu_step_hook   ; 0x3E700E (2 words)
        LB      _modbus_persist_hook    ; 0x3E7010 (2 words)
        LB      _fan_eval_hook          ; 0x3E7012 (2 words)
