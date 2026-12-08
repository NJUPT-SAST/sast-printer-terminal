gdb_port disabled
tcl_port disabled
telnet_port disabled

if {$bridge_action eq "Start"} {
    # OpenOCD's checksum helper also needs SRAM. Keep it above the bridge and its stack.
    [target current] configure -work-area-phys 0x20010000 -work-area-size 0x4000
}

init

proc bridge_start {image} {
    reset halt
    mww 0x20003f00 0
    load_image $image 0x20000000 bin
    verify_image $image 0x20000000 bin
    reg primask 1
    reg control 0
    reg msp 0x20003f00
    reg xpsr 0x01000000
    resume 0x20000000
    sleep 30
    halt
    set boot [lindex [read_memory 0x20003f00 32 1] 0]
    if {$boot != 0x42524745} {
        error "SRAM serial bridge did not initialize"
    }
    resume
    echo "ESP serial bridge ready at 38400 8N1 on PB13/PB14"
}

proc bridge_status {} {
    set counters [read_memory 0x20003f00 32 10]
    if {[lindex $counters 0] != 0x42524745} {
        error "No initialized bridge counters in SRAM"
    }
    echo "HOST -> ESP: bytes=[lindex $counters 1] bad_rx=[lindex $counters 2] overrun=[lindex $counters 3] overflow=[lindex $counters 4]"
    echo "ESP -> HOST: bytes=[lindex $counters 5] bad_rx=[lindex $counters 6] overrun=[lindex $counters 7] overflow=[lindex $counters 8]"
    echo "Software UART TX timing errors=[lindex $counters 9]"
}

set failed [catch {
    switch -- $bridge_action {
        Start { bridge_start $bridge_image }
        Status { bridge_status }
        Stop { reset run }
        default { error "Unknown bridge action" }
    }
} detail]
if {$failed} {
    if {$bridge_action eq "Start"} { catch { reset run } }
    echo $detail
    shutdown error
} else {
    shutdown
}
