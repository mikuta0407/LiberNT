# PROJECT:     LiberNT host-native tests
# LICENSE:     GPL-2.0-or-later (https://spdx.org/licenses/GPL-2.0-or-later)
# PURPOSE:     Check that the NetAdapter translator classifies a frame whose buffer cannot be mapped
# COPYRIGHT:   Copyright 2026 LiberNT
import argparse
from pathlib import Path
import re
import subprocess
import tempfile

PREFIX = r'''
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#define _Use_decl_annotations_
#define RtlEqualMemory(a, b, n) (memcmp((a), (b), (n)) == 0)
typedef unsigned char UINT8;
typedef unsigned int ULONG;
enum { LowPagePriority = 0, MdlMappingNoExecute = 0x40000000 };
typedef enum { NetPacketLayer2TypeUnspecified, NetPacketLayer2TypeNull, NetPacketLayer2TypeEthernet } NET_PACKET_LAYER2_TYPE;
typedef struct _MDL { void *Mapped; } MDL, *PMDL;
typedef struct _NET_BUFFER { PMDL CurrentMdl; ULONG CurrentMdlOffset; } NET_BUFFER;
enum class AddressType : UINT8 { Unicast = 0x1, Multicast = 0x2, Broadcast = 0x3 };
static void *MmGetSystemAddressForMdlSafe(PMDL Mdl, ULONG Priority) { return Mdl->Mapped; }
'''

MAIN = r'''
static int Checks, Failures;
static void Check(int Ok, const char *What)
{
    Checks++;
    if (!Ok)
    {
        Failures++;
        printf("FAIL %s\n", What);
    }
}

int main(void)
{
    static UINT8 Frames[3][8] = {
        { 0, 0, 0x02, 0x00, 0x00, 0x00, 0x00, 0x01 },
        { 0, 0, 0x01, 0x00, 0x5e, 0x00, 0x00, 0x01 },
        { 0, 0, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff },
    };
    MDL Mdl[3] = { { Frames[0] }, { Frames[1] }, { Frames[2] } };
    NET_BUFFER Buffers[3] = { { &Mdl[0], 2 }, { &Mdl[1], 2 }, { &Mdl[2], 2 } };
    MDL Unmapped = { nullptr };
    NET_BUFFER Lost = { &Unmapped, 2 };
    pid_t Pid;
    int Status;

    Check(NxGetPacketAddressType(NetPacketLayer2TypeEthernet, Buffers[0]) == AddressType::Unicast &&
          NxGetPacketAddressType(NetPacketLayer2TypeEthernet, Buffers[1]) == AddressType::Multicast &&
          NxGetPacketAddressType(NetPacketLayer2TypeEthernet, Buffers[2]) == AddressType::Broadcast,
          "mapped Ethernet frames were not classified by their destination address");

    Pid = fork();
    if (!Pid)
        _exit(NxGetPacketAddressType(NetPacketLayer2TypeEthernet, Lost) == AddressType::Unicast ? 0 : 2);
    waitpid(Pid, &Status, 0);
    Check(WIFEXITED(Status) && WEXITSTATUS(Status) == 0,
          "a frame whose buffer could not be mapped to system space was read through a null address");
    printf("checks: %d failures: %d\n", Checks, Failures);
    return Failures != 0;
}
'''


def function(source, name):
    match = re.search(r'(?ms)^' + re.escape(name) + r'\([^;{]*?\)\n(?:/\*.*?\*/\n)?\{', source)
    start = match.start()
    while re.fullmatch(r'[A-Za-z_][\w ]*', source[source.rfind('\n', 0, start - 1) + 1:start].strip()):
        start = source.rfind('\n', 0, start - 1) + 1
    return source[start:source.index('\n}', match.end()) + 2] + '\n'


parser = argparse.ArgumentParser()
parser.add_argument('--root', type=Path, required=True)
parser.add_argument('--cc', required=True)
options = parser.parse_args()
source = (options.root / 'drivers/network/netadaptercx/netcx/translator/nxpacketlayout.cpp').read_text(errors='replace').replace('\r\n', '\n')
code = PREFIX + function(source, 'NxGetPacketAddressType') + MAIN
with tempfile.TemporaryDirectory() as temp:
    path, binary = Path(temp) / 'test.cpp', Path(temp) / 'test'
    path.write_text(code)
    subprocess.run([options.cc, '-x', 'c++', '-std=gnu++17', '-w', str(path), '-lstdc++', '-o', str(binary)], check=True)
    raise SystemExit(1 if subprocess.run([str(binary)]).returncode else 0)
