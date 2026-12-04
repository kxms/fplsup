.syntax unified
.arm
.text
.balign 4
.global fpl_display_menu_selected_veneer
.type fpl_display_menu_selected_veneer,%function
fpl_display_menu_selected_veneer:
    push {r4,lr}
    mov r4,sp
    bic sp,sp,#7
    bl fpl_display_menu_selected_c
    mov sp,r4
    pop {r4,pc}
.size fpl_display_menu_selected_veneer,.-fpl_display_menu_selected_veneer
