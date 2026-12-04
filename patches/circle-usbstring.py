#!/usr/bin/env python3
# gilius: an empty USB string descriptor (bLength 2) is valid: some
# receivers send one (8BitDo NEOGEO); Circle stopped on an assert.
# Usage: circle-usbstring.py <circle dir>
import sys
root=sys.argv[1]
def edit(path, a, b):
    p=f'{root}/{path}'; t=open(p).read()
    if b in t: return
    assert t.count(a)==1, (path, a[:60])
    open(p,'w').write(t.replace(a,b))
edit('lib/usb/usbstring.cpp', '''	// convert into ASCII string
	assert (m_pUSBString->bLength > 2);''', '''	// convert into ASCII string (gilius: an empty one is valid too)
	assert (m_pUSBString->bLength >= 2);''')
