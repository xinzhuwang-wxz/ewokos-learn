@/bin/ipcserv /drivers/virt/virt_uartd   /dev/tty0

$

@/bin/ipcserv /drivers/timerd
@/bin/ipcserv /drivers/nulld                /dev/null
@/bin/ipcserv /drivers/piped                /dev/pipe0
@/bin/ipcserv /drivers/ramfsd               /tmp

@/bin/ipcserv /drivers/displaymand
@/bin/ipcserv /drivers/virt/virt_fbdisplayd /dev/disp0
@/bin/ipcserv /drivers/fontd
@/bin/ipcserv /drivers/virt/virt_keybd      /dev/keyb0
@/bin/ipcserv /drivers/consoled             -i /dev/keyb0
@/bin/ipcserv /sbin/sessiond

@/bin/bgrun /bin/session -r
@/bin/bgrun /bin/session -r -t /dev/console0
