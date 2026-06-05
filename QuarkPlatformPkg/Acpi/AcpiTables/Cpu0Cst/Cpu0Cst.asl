/** @file
CPU C State control methods

Copyright (c) 2013-2015 Intel Corporation.

SPDX-License-Identifier: BSD-2-Clause-Patent

**/

DefinitionBlock (
    "Cpu0Cst.aml",
    "SSDT",
    0x01,
    "SsgPmm",
    "Cpu0Cst",
    0x0011
    )
{
    External(\_PR.CPU0, DeviceObj)

    Scope(\_PR.CPU0)
    {
        Method(_CST, 0)
        {
            //
            // Two C-states:
            //   C1: Auto-Halt (HLT)
            //   C2: Stop Grant via P_LVL2 I/O read
            //
            Return (Package()
            {
                2,  // number of C-states

                // C1: Auto-Halt
                Package()
                {
                    ResourceTemplate()
                    {
                        // FFixedHW C1 (HLT)
                        Register(FFixedHW, 0, 0, 0)
                    },
                    1,      // C1 state type
                    1,      // latency (µs, small)
                    1000    // power (mW, estimate)
                },

                // C2: Stop Grant via P_LVL2
                Package()
                {
                    ResourceTemplate()
                    {
                        // SystemIO register for P_LVL2 (PMBA + 4h)
                        Register(SystemIO, 8, 0, 0x5004)
                    },
                    2,      // C2 state type
                    100,    // latency (µs, higher than C1)
                    500     // power (mW, lower than C1)
                }
            })
        }
    }
}
