/* Exercise the real QCA setup with a USB-rootfs callback during firmware IO. */
#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>
#include <bsp/bsp_usb.h>
#include <ewoksys/usbhci.h>
static int in_handler, usb_calls, firmware_opens, nested_calls, reset_pending;
static int fail_open, bulk_mode, bulk_faults;
static unsigned assertion_count;
static const char *fixture;
static bsp_usb_dev_t device;
static const uint8_t bluetooth_config[] = {
    9,USB_DESC_INTERFACE,0,0,0,0xe0,1,1,0,
    7,USB_DESC_ENDPOINT,0x81,3,16,0,1,
    7,USB_DESC_ENDPOINT,0x82,2,64,0,0,
    7,USB_DESC_ENDPOINT,0x02,2,64,0,0
};
static void checked_assert(int condition) { assert(condition); }
#undef assert
#define assert(condition) do { assertion_count++; checked_assert(!!(condition)); } while (0)
static int fw_open(const char *path, int flags) {
    assert(!in_handler); /* A USB-root read must be able to reenter the host. */
    assert(strstr(path, "rampatch_usb_00130201.bin"));
    firmware_opens++;
    proto_t out={0};
    assert(bsp_usb_bt_cntl(NULL, 1, USBHCI_CMD_INFO, NULL, &out)==0);
    assert(out.ints[0]==1 && out.ints[1]==0);
    nested_calls++;
    return fail_open ? -1 : open(fixture, flags);
}
static int no_sleep(useconds_t us) { (void)us; return 0; }
#define open fw_open
#define usleep no_sleep
#ifndef USB_BT_SOURCE
#define USB_BT_SOURCE "../system/libs/bsp/src/bsp_usbbt.c"
#endif
#include USB_BT_SOURCE
#undef open
#undef usleep

static void set16(uint8_t *p, unsigned v) { p[0]=v;p[1]=v>>8; }
static void set32(uint8_t *p, unsigned v) { set16(p,v);set16(p+2,v>>16); }
uint64_t kernel_tic_ms(int unused) { static uint64_t t; (void)unused;return ++t; }
void slog(const char *format, ...) { (void)format; }
int bsp_usb_control_xfer(bsp_usb_dev_t *d, usb_setup_pkt_t *s, void *buf, bool input) {
    (void)d; (void)input; assert(!in_handler); usb_calls++;
    uint8_t *p=buf;
    if (s->bRequest==9) {
        memset(p,0,s->wLength);set32(p,0x00130201);set32(p+4,0x38e6);
    } else if (s->bRequest==5) p[0]=0x40; /* NVM already loaded. */
    else if (s->bmRequestType==0x20) reset_pending=1;
    return s->wLength;
}
int bsp_usb_bulk_xfer(bsp_usb_dev_t *d,uint8_t e,void *p,int n,bool input) {
    (void)d;(void)e;(void)p;(void)input;assert(!in_handler);usb_calls++;
    if (bulk_mode) bulk_faults++;
    if (bulk_mode==1) return n-1;
    if (bulk_mode==2) return -1;
    return n;
}
int bsp_usb_int_in_poll(bsp_usb_dev_t *d,uint8_t e,void *p,int n) {
    (void)d;(void)e;(void)n;
    if (!reset_pending) return 0;
    const uint8_t reply[]={0x0e,4,1,3,12,0};memcpy(p,reply,sizeof(reply));
    reset_pending=0;return sizeof(reply);
}
int bsp_usb_bulk_in_poll(bsp_usb_dev_t *d,uint8_t e,void *p,int n) {
    (void)d;(void)e;(void)p;(void)n;return 0;
}
int bsp_usb_int_in_open(bsp_usb_dev_t *d,uint8_t e,uint16_t m,uint8_t i) {
    (void)d;(void)e;(void)m;(void)i;return 0;
}
int bsp_usb_bulk_open(bsp_usb_dev_t *d,uint8_t e,uint16_t m) {
    (void)d;(void)e;(void)m;return 0;
}
bool bsp_usb_xhci_owned(bsp_usb_dev_t *d) { return d!=NULL; }
static proto_factor_t *addi(proto_t *p,int n) { p->ints[p->count++]=n;return PF; }
static proto_factor_t *add(proto_t *p,const void *data,uint32_t n) {
    (void)p;(void)data;(void)n;return PF;
}
proto_factor_t *get_proto_factor(void) { static proto_factor_t f={addi,add};return &f; }
int proto_read_int(proto_t *p) { (void)p;return 0; }
void *proto_read(proto_t *p,int32_t *n) { (void)p;*n=0;return NULL; }
static void claim(void) {
    bsp_usb_bt_reset();
    assert(bsp_usb_bt_probe(&device,0x0489,0xe0a1,
                            bluetooth_config,sizeof(bluetooth_config))==0);
    assert(bt.dev==&device && bt.claimed && !bt.ready && bt.ep_out==2 &&
           bt.ep_evt==0x81 && bt.ep_in==0x82);
}
static void reject_bad_probe(void) {
    const uint8_t malformed[]={1,USB_DESC_INTERFACE};
    bsp_usb_bt_reset();
    assert(bsp_usb_bt_probe(&device,0x1234,0,
                            bluetooth_config,sizeof(bluetooth_config))==-1);
    assert(!bt.claimed);
    assert(bsp_usb_bt_probe(&device,0x0489,0xe0a1,malformed,sizeof(malformed))==-1);
    assert(!bt.claimed);
}
static void request(void) {
    int calls=usb_calls;
    in_handler=1;
    assert(bsp_usb_bt_cntl(NULL,1,USBHCI_CMD_SETUP,NULL,NULL)==-1);
    in_handler=0;
    assert(usb_calls==calls);
}
static void dfu_failure_and_recovery(int mode) {
    int opens=firmware_opens,faults=bulk_faults;
    claim();bulk_mode=mode;request();bsp_usb_bt_poll();
    assert(!bt.ready && !bt.busy && firmware_opens==opens+1);
    assert(bulk_faults==faults+1 && !reset_pending);
    bulk_mode=0;request();bsp_usb_bt_poll();
    assert(bt.ready && !bt.busy && firmware_opens==opens+2);
}
int main(int argc,char **argv) {
    assert(argc==2);fixture=argv[1];
    uint8_t fw[44]={1};set32(fw,40u<<8|1);set16(fw+16,0x13);
    set16(fw+18,0x0201);set16(fw+20,0x38e7);
    int fd=open(fixture,O_CREAT|O_TRUNC|O_WRONLY,0600);assert(fd>=0);
    assert(write(fd,fw,sizeof(fw))==sizeof(fw));close(fd);
    reject_bad_probe();
    claim();request();request(); /* Coalesce requests; no IO in either handler. */
    bsp_usb_bt_poll();assert(bt.ready && !bt.busy && firmware_opens==1 && nested_calls==1);
    int calls=usb_calls;
    assert(bsp_usb_bt_cntl(NULL,1,USBHCI_CMD_SETUP,NULL,NULL)==0);
    assert(usb_calls==calls);
    int opens=firmware_opens;
    claim();fail_open=1;request();bsp_usb_bt_poll();
    assert(!bt.ready && !bt.busy && firmware_opens==opens+1);
    fail_open=0;request();bsp_usb_bt_poll();
    assert(bt.ready && firmware_opens==opens+2);
    dfu_failure_and_recovery(1);
    dfu_failure_and_recovery(2);
    claim();request();bsp_usb_bt_reset();calls=usb_calls;bsp_usb_bt_poll();assert(usb_calls==calls);
    printf("USB Bluetooth setup/DFU/enumeration/recovery: PASS assertions=%u\n",
           assertion_count);
    return 0;
}
