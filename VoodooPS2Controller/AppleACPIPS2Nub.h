/*
 * Copyright (c) 2005 Apple Computer, Inc. All rights reserved.
 *
 * @APPLE_LICENSE_HEADER_START@
 *
 * This file contains Original Code and/or Modifications of Original Code
 * as defined in and that are subject to the Apple Public Source License
 * Version 2.0 (the 'License'). You may not use this file except in compliance
 * with the License. Please obtain a copy of the License at
 * http://www.opensource.apple.com/apsl/ and read it before using this file.
 *
 * The Original Code and all software distributed under the License are
 * distributed on an 'AS IS' basis, WITHOUT WARRANTY OF ANY KIND, EITHER
 * EXPRESS OR IMPLIED, AND APPLE HEREBY DISCLAIMS ALL SUCH WARRANTIES,
 * INCLUDING WITHOUT LIMITATION, ANY WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE, QUIET ENJOYMENT OR NON-INFRINGEMENT.
 * Please see the License for the specific language governing rights and
 * limitations under the License.
 *
 * @APPLE_LICENSE_HEADER_END@
 */

#ifndef __AppleACPIPS2Nub__
#define __AppleACPIPS2Nub__

#include <IOKit/IOService.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/acpi/IOACPITypes.h>

#include "ApplePS2Device.h"

#define EXPORT __attribute__((visibility("default")))

class IOPlatformExpert;

class EXPORT AppleACPIPS2Nub: public IOPlatformDevice
{
    typedef IOPlatformDevice super;
    OSDeclareDefaultStructors(AppleACPIPS2Nub);

private:
    OSArray *m_interruptControllers;
    OSArray *m_interruptSpecifiers;
    thread_call_t _serviceRegisterThreadCall {0};

    static void registerServiceCallout(thread_call_param_t param0,
                                       thread_call_param_t param1);

    enum LegacyInterrupts
    {
        LEGACY_KEYBOARD_IRQ = 1,
    };

public:
    bool start(IOService *provider) override;
    void stop(IOService *provider) override;
    virtual void mergeInterruptProperties(IOService *pnpProvider, long source);

    IOReturn registerInterrupt(int source, OSObject *target,
                               IOInterruptAction handler,
                               void *refCon = 0) override;
    IOReturn unregisterInterrupt(int source) override;
    IOReturn getInterruptType(int source, int *interruptType) override;
    IOReturn enableInterrupt(int source) override;
    IOReturn disableInterrupt(int source) override;

    bool compareName( OSString * name, OSString ** matched = 0 ) const override;
    IOReturn getResources( void ) override;

    // Forward ACPI notifications to the keyboard driver.
    IOReturn message( UInt32 type, IOService *provider, void *argument ) override;
};

#endif
