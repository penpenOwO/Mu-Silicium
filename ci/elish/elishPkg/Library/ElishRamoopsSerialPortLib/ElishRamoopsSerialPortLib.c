/** @file
  ElishRamoopsSerialPortLib - route the EDK II console into the ramoops console zone.

  Why this exists: this board has no UART, the UEFI framebuffer is not initialised during
  bring-up (the splash the user sees is the bootloader's, not ours), and /dev/mem is not
  compiled into the stock Android kernel. So the only way to see what the firmware did
  before it stopped is to let it write into the region the stock kernel already treats as
  pstore: the 4 MiB ramoops reservation at 0xB0000000, of which the first 2 MiB is the
  console zone (the kernel's built-in ramoops_memreserve=4M).

  The zone layout is Linux's `struct persistent_ram_buffer` (drivers/staging/android/
  ramoops / fs/pstore/ram_core.c):

      offset 0   u32  sig    PERSISTENT_RAM_SIG = 0x43474244 ("DBGC")
      offset 4   u32  start  write cursor (ring)
      offset 8   u32  size   valid bytes
      offset 12  ...  data

  On the next normal boot the kernel's persistent_ram probe finds the signature inside its
  reserved range and exposes the bytes as /sys/fs/pstore/console-ramoops-0, which an
  unprivileged user cannot read but `adb shell su -c cat` can.

  This is deliberately a SerialPortLib and not a DebugLib: MdeModulePkg's DebugLib calls
  SerialPortInitialize once and then SerialPortWrite for every character, so no platform
  DEBUG routing has to change - the console simply becomes the ramoops zone.

  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Uefi.h>
#include <Library/SerialPortLib.h>
#include <Library/IoLib.h>

#define RAMOOPS_CONSOLE_BASE  0xB0000000U
#define RAMOOPS_CONSOLE_SIZE  0x200000U
#define RAMOOPS_SIGNATURE     0x43474244U   // "DBGC" (PERSISTENT_RAM_SIG)
#define RAMOOPS_HEADER_SIZE   12U
#define RAMOOPS_DATA_SIZE     (RAMOOPS_CONSOLE_SIZE - RAMOOPS_HEADER_SIZE)

STATIC BOOLEAN  mReady = FALSE;

STATIC
VOID
ResetHeader (
  VOID
  )
{
  MmioWrite32 (RAMOOPS_CONSOLE_BASE,     RAMOOPS_SIGNATURE);
  MmioWrite32 (RAMOOPS_CONSOLE_BASE + 4, 0);
  MmioWrite32 (RAMOOPS_CONSOLE_BASE + 8, 0);
}

/**
  Append one byte to the ring, keeping the header consistent.

  The ring is written byte by byte rather than through a cached copy because the header is
  the only state that survives a reset - if the firmware hangs half way through a line the
  kernel must still find a coherent size/write pair.
**/
STATIC
VOID
AppendByte (
  IN UINT8  Byte
  )
{
  UINT32  Start;
  UINT32  Size;

  Start = MmioRead32 (RAMOOPS_CONSOLE_BASE + 4);
  Size  = MmioRead32 (RAMOOPS_CONSOLE_BASE + 8);

  // Something else left a header behind, or the values are not sane: start over.
  if ((MmioRead32 (RAMOOPS_CONSOLE_BASE) != RAMOOPS_SIGNATURE) ||
      (Start >= RAMOOPS_DATA_SIZE) ||
      (Size > RAMOOPS_DATA_SIZE))
  {
    ResetHeader ();
    Start = 0;
    Size  = 0;
  }

  MmioWrite8 (RAMOOPS_CONSOLE_BASE + RAMOOPS_HEADER_SIZE + Start, Byte);

  Start = (Start + 1 == RAMOOPS_DATA_SIZE) ? 0 : Start + 1;
  if (Size < RAMOOPS_DATA_SIZE) {
    Size++;
  }

  MmioWrite32 (RAMOOPS_CONSOLE_BASE + 4, Start);
  MmioWrite32 (RAMOOPS_CONSOLE_BASE + 8, Size);
}

/**
  Initialize the serial device hardware.

  @retval RETURN_SUCCESS   The serial device was initialized.
**/
UINTN
EFIAPI
SerialPortInitialize (
  VOID
  )
{
  if (!mReady) {
    ResetHeader ();
    mReady = TRUE;

    // Announce ourselves: if pstore ends up holding only this banner, the library ran but
    // nothing ever printed afterwards, which by itself localises the hang.
    STATIC CONST CHAR8  Banner[] = "\n[ElishRamoopsSerialPortLib] console attached\n";
    for (UINTN Index = 0; Banner[Index] != '\0'; Index++) {
      AppendByte ((UINT8)Banner[Index]);
    }
  }

  return RETURN_SUCCESS;
}

/**
  Write data to the serial device.

  @param  Buffer[in]  The data to send.
  @param  NumberOfBytes    Number of bytes to write.

  @return The number of bytes written.
**/
UINTN
EFIAPI
SerialPortWrite (
  IN UINT8  *Buffer,
  IN UINTN  NumberOfBytes
  )
{
  UINTN  Index;

  if (!mReady) {
    SerialPortInitialize ();
  }

  for (Index = 0; Index < NumberOfBytes; Index++) {
    AppendByte (Buffer[Index]);
  }

  return NumberOfBytes;
}

/**
  Read data from the serial device. There is no input path here.

  @return 0
**/
UINTN
EFIAPI
SerialPortRead (
  OUT UINT8  *Buffer,
  IN  UINTN  NumberOfBytes
  )
{
  return 0;
}

/**
  Poll the serial device for input. Never any input.

  @retval FALSE
**/
BOOLEAN
EFIAPI
SerialPortPoll (
  VOID
  )
{
  return FALSE;
}

/**
  Set the control bits. Unsupported.

  @return RETURN_UNSUPPORTED
**/
UINTN
EFIAPI
SerialPortSetControl (
  IN UINT32  Control
  )
{
  return RETURN_UNSUPPORTED;
}

/**
  Get the control bits. Reports "nothing".

  @return RETURN_SUCCESS
**/
UINTN
EFIAPI
SerialPortGetControl (
  OUT UINT32  *Control
  )
{
  *Control = 0;
  return RETURN_SUCCESS;
}

/**
  Set the attributes. Unsupported - the zone is memory, not a UART.

  @return RETURN_UNSUPPORTED
**/
UINTN
EFIAPI
SerialPortSetAttributes (
  IN OUT UINT64              *BaudRate,
  IN OUT UINT32              *ReceiveFifoDepth,
  IN OUT UINT32              *Timeout,
  IN OUT EFI_PARITY_TYPE     *Parity,
  IN OUT UINT8               *DataBits,
  IN OUT EFI_STOP_BITS_TYPE  *StopBits
  )
{
  return RETURN_UNSUPPORTED;
}
