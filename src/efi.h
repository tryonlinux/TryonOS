// Minimal UEFI definitions: only what TryonOS uses.
#pragma once

typedef unsigned long long u64; typedef long long i64;
typedef unsigned int u32; typedef int i32;
typedef unsigned short u16; typedef short i16;
typedef unsigned char u8;
typedef u64 UINTN; typedef u64 EFI_STATUS; typedef void *EFI_HANDLE; typedef void *EFI_EVENT;
typedef u16 CHAR16;
#define ERR(s) ((i64)(s) < 0)
#define EFI_NOT_READY 0x8000000000000006ULL

typedef struct { u32 a; u16 b, c; u8 d[8]; } EFI_GUID;
typedef struct { u64 Signature; u32 Revision, HeaderSize, CRC32, Reserved; } TABLE_HEADER;
typedef struct { u16 Year; u8 Month, Day, Hour, Minute, Second, Pad1; u32 Nanosecond; i16 TimeZone; u8 Daylight, Pad2; } EFI_TIME;

typedef struct { u16 ScanCode; CHAR16 UnicodeChar; } INPUT_KEY;
typedef struct { INPUT_KEY Key; u32 ShiftState; u8 ToggleState; } KEY_DATA;
typedef struct TEXT_IN {
    EFI_STATUS (*Reset)(struct TEXT_IN *, u8);
    EFI_STATUS (*ReadKeyStroke)(struct TEXT_IN *, INPUT_KEY *);
    EFI_EVENT WaitForKey;
} TEXT_IN;
typedef struct TEXT_IN_EX {
    EFI_STATUS (*Reset)(struct TEXT_IN_EX *, u8);
    EFI_STATUS (*ReadKeyStrokeEx)(struct TEXT_IN_EX *, KEY_DATA *);
    EFI_EVENT WaitForKeyEx;
} TEXT_IN_EX;

typedef struct { i32 MaxMode, Mode, Attribute, CursorColumn, CursorRow; u8 CursorVisible; } TEXT_MODE;
typedef struct TEXT_OUT {
    void *Reset;
    EFI_STATUS (*OutputString)(struct TEXT_OUT *, CHAR16 *);
    void *TestString;
    EFI_STATUS (*QueryMode)(struct TEXT_OUT *, UINTN, UINTN *, UINTN *);
    EFI_STATUS (*SetMode)(struct TEXT_OUT *, UINTN);
    EFI_STATUS (*SetAttribute)(struct TEXT_OUT *, UINTN);
    EFI_STATUS (*ClearScreen)(struct TEXT_OUT *);
    EFI_STATUS (*SetCursorPosition)(struct TEXT_OUT *, UINTN, UINTN);
    EFI_STATUS (*EnableCursor)(struct TEXT_OUT *, u8);
    TEXT_MODE *Mode;
} TEXT_OUT;

typedef struct {
    TABLE_HEADER Hdr;
    EFI_STATUS (*GetTime)(EFI_TIME *, void *);
    void *SetTime, *GetWakeupTime, *SetWakeupTime, *SetVirtualAddressMap, *ConvertPointer,
         *GetVariable, *GetNextVariableName, *SetVariable, *GetNextHighMonotonicCount;
    void (*ResetSystem)(u32 type, EFI_STATUS status, UINTN size, void *data);
} RUNTIME_SERVICES;

typedef struct {
    TABLE_HEADER Hdr;
    UINTN (*RaiseTPL)(UINTN);
    void (*RestoreTPL)(UINTN);
    EFI_STATUS (*AllocatePages)(u32 how, u32 memtype, UINTN pages, u64 *addr);
    EFI_STATUS (*FreePages)(u64 addr, UINTN pages);
    EFI_STATUS (*GetMemoryMap)(UINTN *size, void *map, UINTN *key, UINTN *desc_size, u32 *desc_version);
    EFI_STATUS (*AllocatePool)(u32 type, UINTN size, void **buf);
    EFI_STATUS (*FreePool)(void *);
    EFI_STATUS (*CreateEvent)(u32 type, UINTN tpl, void *notify, void *context, EFI_EVENT *event);
    void *SetTimer;
    EFI_STATUS (*WaitForEvent)(UINTN, EFI_EVENT *, UINTN *);
    void *SignalEvent;
    EFI_STATUS (*CloseEvent)(EFI_EVENT);
    EFI_STATUS (*CheckEvent)(EFI_EVENT);
    void *InstallProtocolInterface,
         *ReinstallProtocolInterface, *UninstallProtocolInterface;
    EFI_STATUS (*HandleProtocol)(EFI_HANDLE, EFI_GUID *, void **);
    void *Reserved, *RegisterProtocolNotify, *LocateHandle, *LocateDevicePath;
    EFI_STATUS (*InstallConfigurationTable)(EFI_GUID *, void *table);
    EFI_STATUS (*LoadImage)(u8 boot_policy, EFI_HANDLE parent, void *path, void *src, UINTN size, EFI_HANDLE *out);
    EFI_STATUS (*StartImage)(EFI_HANDLE, UINTN *exit_size, CHAR16 **exit_data);
    void *Exit, *UnloadImage, *ExitBootServices, *GetNextMonotonicCount;
    EFI_STATUS (*Stall)(UINTN microseconds);
    EFI_STATUS (*SetWatchdogTimer)(UINTN, u64, UINTN, CHAR16 *);
    EFI_STATUS (*ConnectController)(EFI_HANDLE, EFI_HANDLE *, void *, u8);
    EFI_STATUS (*DisconnectController)(EFI_HANDLE, EFI_HANDLE, EFI_HANDLE);
    void *OpenProtocol, *CloseProtocol, *OpenProtocolInformation, *ProtocolsPerHandle;
    EFI_STATUS (*LocateHandleBuffer)(u32, EFI_GUID *, void *, UINTN *, EFI_HANDLE **);
    EFI_STATUS (*LocateProtocol)(EFI_GUID *, void *registration, void **interface);
} BOOT_SERVICES;

// Graphics output: the screen as pixels. Blt copies a picture (4 bytes a pixel: blue, green,
// red, unused) onto the screen; operation 2 = from our picture to the screen.
typedef struct { u32 Version, Width, Height, PixelFormat, Masks[4], PixelsPerScanLine; } GOP_MODE_INFO;
typedef struct { u32 MaxMode, Mode; GOP_MODE_INFO *Info; UINTN SizeOfInfo; u64 FrameBufferBase; UINTN FrameBufferSize; } GOP_MODE;
typedef struct GOP {
    void *QueryMode, *SetMode;
    EFI_STATUS (*Blt)(struct GOP *, void *picture, u32 operation, UINTN sx, UINTN sy, UINTN dx, UINTN dy,
                      UINTN width, UINTN height, UINTN delta);
    GOP_MODE *Mode;
} GOP;

// Multi-processor services: run code on the CPU's other cores ("APs"; the main core is the "BSP").
typedef struct MP_SERVICES {
    EFI_STATUS (*GetNumberOfProcessors)(struct MP_SERVICES *, UINTN *total, UINTN *enabled);
    void *GetProcessorInfo;
    EFI_STATUS (*StartupAllAPs)(struct MP_SERVICES *, void (*procedure)(void *), u8 single_thread,
                                EFI_EVENT wait_event, UINTN timeout_us, void *argument, UINTN **failed);
    void *StartupThisAP, *SwitchBSP, *EnableDisableAP, *WhoAmI;
} MP_SERVICES;

typedef struct {
    TABLE_HEADER Hdr;
    CHAR16 *FirmwareVendor; u32 FirmwareRevision;
    EFI_HANDLE ConsoleInHandle;  TEXT_IN *ConIn;
    EFI_HANDLE ConsoleOutHandle; TEXT_OUT *ConOut;
    EFI_HANDLE StandardErrorHandle; TEXT_OUT *StdErr;
    RUNTIME_SERVICES *RuntimeServices;
    BOOT_SERVICES *BootServices;
    UINTN NumberOfTableEntries;                 // tables the firmware (or a program) left for others
    struct { EFI_GUID guid; void *table; } *ConfigurationTable;
} SYSTEM_TABLE;

typedef struct FILE {
    u64 Revision;
    EFI_STATUS (*Open)(struct FILE *, struct FILE **, CHAR16 *, u64 mode, u64 attr);
    EFI_STATUS (*Close)(struct FILE *);
    EFI_STATUS (*Delete)(struct FILE *);
    EFI_STATUS (*Read)(struct FILE *, UINTN *, void *);
    EFI_STATUS (*Write)(struct FILE *, UINTN *, void *);
    void *GetPosition, *SetPosition;
    EFI_STATUS (*GetInfo)(struct FILE *, EFI_GUID *, UINTN *, void *);
    EFI_STATUS (*SetInfo)(struct FILE *, EFI_GUID *, UINTN, void *);
    EFI_STATUS (*Flush)(struct FILE *);
} FILE;
typedef struct FS { u64 Revision; EFI_STATUS (*OpenVolume)(struct FS *, FILE **); } FS;
typedef struct {
    u32 Revision; EFI_HANDLE Parent; SYSTEM_TABLE *ST; EFI_HANDLE DeviceHandle;
    void *FilePath, *Reserved;
    u32 LoadOptionsSize; void *LoadOptions;
    void *ImageBase; u64 ImageSize; u32 ImageCodeType, ImageDataType;   // 1 an app, 3 a driver
    void *Unload;
} LOADED_IMAGE;
typedef struct { u64 Size, FileSize, PhysicalSize; u8 Times[48]; u64 Attribute; CHAR16 Name[256]; } FILE_INFO;
typedef struct { u64 Size; u8 ReadOnly; u64 VolumeSize, FreeSpace; u32 BlockSize; CHAR16 Label[64]; } FILE_SYSTEM_INFO;
// One entry of the memory map: a run of 4 KB pages and what they are used for.
typedef struct { u32 Type; u64 PhysicalStart, VirtualStart, NumberOfPages, Attribute; } MEMORY_DESCRIPTOR;

#define MODE_READ   1ULL
#define MODE_WRITE  2ULL
#define MODE_CREATE 0x8000000000000000ULL
#define ATTR_DIR    0x10ULL
