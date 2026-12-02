#ifndef MINIOS_XHCI_H
#define MINIOS_XHCI_H

/* MiniOS 2.0 Polling USB xHCI HID Boot Protocol Keyboard & Mouse Driver (MIT). */
int  xhci_init(void);
void xhci_poll(void);
int  xhci_active(void);

#endif /* MINIOS_XHCI_H */
