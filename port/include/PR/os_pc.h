/*
 * What the native port adds to libultra's interface: the memory that stands
 * in for the N64's RDRAM, addresses as wide as the host's, and the few
 * routines that the game's code calls only in a native build.
 *
 * ultra64.h includes this after libultra's headers, so that its macros
 * replace theirs.
 */

#ifndef _OS_PC_H_
#define _OS_PC_H_

#include <PR/ultratypes.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The N64's memory with the Expansion Pak: the game places its heaps, frame
   buffers and some buffers at fixed addresses in it, which a native build
   finds at the same offsets in this array. */
#define PC_RDRAM_SIZE 0x800000
#define PC_RDRAM_BASE 0x80000000u
extern u8 osPcRdram[PC_RDRAM_SIZE];

/* The memory at an address of the N64's KSEG0, an address constant */
#define PcRdramAddress(address) (&osPcRdram[(u32)(address) - PC_RDRAM_BASE])

/* The RCP reads the host's memory, so a physical address is the host's
   address. Virtual addresses that a mapping set by osPcMapRange covers are
   translated through it, as the TLB did. */
uintptr_t osPcVirtualToPhysical(const void *address);
#undef osVirtualToPhysical
#define osVirtualToPhysical(address) osPcVirtualToPhysical(address)

#undef OS_K0_TO_PHYSICAL
#undef OS_K1_TO_PHYSICAL
#undef OS_PHYSICAL_TO_K0
#undef OS_PHYSICAL_TO_K1
#define OS_K0_TO_PHYSICAL(address) ((uintptr_t)(address))
#define OS_K1_TO_PHYSICAL(address) ((uintptr_t)(address))
#define OS_PHYSICAL_TO_K0(address) ((void *)(uintptr_t)(address))
#define OS_PHYSICAL_TO_K1(address) ((void *)(uintptr_t)(address))

/* A segmented address that holds a host's address: the RSP adds the
   segment's base to it, as the N64's adds the base to the low 24 bits of a
   segmented address. The segment goes in the top byte, which no host's
   address in user space uses. */
#define PC_SEGMENT_SHIFT 56
#define osPcSegmentAddress(segment, address) \
    ((void *)((uintptr_t)(address) + ((uintptr_t)(segment) << PC_SEGMENT_SHIFT)))

/* Maps size bytes of virtual addresses from virtualAddress onto the host's
   memory at hostAddress, as osMapTLB mapped them onto physical memory, in
   place of any mapping there before. */
void osPcMapRange(u32 virtualAddress, void *hostAddress, u32 size);

/* osMapTLB with the host's physical addresses: maps a TLB entry's even and
   odd pages onto the host's memory at evenPhysical and oddPhysical, which
   osVirtualToPhysical gives, or leaves a page unmapped where its address is
   PC_UNMAPPED_PAGE, as the N64's -1 did. */
#define PC_UNMAPPED_PAGE ((uintptr_t)-1)
void osPcMapTLB(
    s32 index,
    u32 pageMask,
    void *virtualAddress,
    uintptr_t evenPhysical,
    uintptr_t oddPhysical,
    s32 asid
);
#define osMapTLB(index, pageMask, virtualAddress, evenPhysical, oddPhysical, asid) \
    osPcMapTLB((index), (pageMask), (virtualAddress), (evenPhysical), (oddPhysical), (asid))

/* Removes every mapping, as osUnmapTLBAll does */
void osPcUnmapAll(void);

/* The host's address of a virtual address that a mapping covers, or NULL */
void *osPcTranslate(u32 virtualAddress);

/* Marks size bytes from start as holding data in the ROM's big-endian
   order, as the game loaded it, for the renderer to read their display
   lists, vertices, matrices and textures so. It reads all other memory in
   the host's order. Every read from the cartridge marks the bytes that it
   fills; code that writes values of its own over them unmarks them. Marks
   are exact to the byte. */
void osPcMarkRomOrder(const void *start, u32 size);
void osPcUnmarkRomOrder(const void *start, u32 size);
/* Whether the byte at address lies in a range marked as in the ROM's
   order */
int osPcIsRomOrder(const void *address);

/* An array of the game's that the N64 build initializes with data from the
   ROM, and that a native build reads from the player's ROM instead of
   holding a copy: size bytes from romOffset, of elements of elementSize
   bytes, which the ROM holds in its big-endian order. */
typedef struct {
    void *start;
    u32 size;
    u32 elementSize;
    u32 romOffset;
} OSPcRomArray;

/* Fills an array from the inserted cartridge's ROM with the values that the
   N64 build's initializer gives it, each element in the host's order */
void osPcFillRomArray(const OSPcRomArray *array);

/* Puts the variables of the code segment with the number that
   rom_file_offsets.h gives it back to their values at start-up, as reading
   the segment from ROM and clearing its bss did on the N64: those that
   PcInitOs found, the arrays filled from the ROM before it included. */
void osPcResetSegment(u32 segmentNumber);

/* Brings the memory in a range up to date with what the RDP has drawn
   there, for the CPU to read. The N64's RDP wrote its images to memory as it
   drew; the port's draws them on the GPU and copies them back only when
   something reads them. The renderer provides it. */
void osPcSyncRdpWrites(const void *start, u32 size);

/* Blocks the calling thread until the next interrupt, for a thread that
   would otherwise spin until an interrupt or another thread changes
   something */
void osPcWaitForInterrupt(void);

/* Set when an interrupt has made a thread of higher priority than the
   running one runnable. The running thread gives up the CPU at its next
   libultra call, or at a long loop's osPcReachPreemptionPoint. The host
   thread that raises the interrupt sets it while the running thread reads
   it, so both go through atomics; osPcPreempt then takes the scheduler's
   lock, which orders everything else. */
extern int osPcPreemptPending;
void osPcPreempt(void);
#define osPcIsPreemptPending() __atomic_load_n(&osPcPreemptPending, __ATOMIC_RELAXED)
#define osPcReachPreemptionPoint() (osPcIsPreemptPending() ? osPcPreempt() : (void)0)

/* The game calls this at the end of each of its frames, once it has read
   the controllers, updated and drawn, and the platform's hook, if it set
   one, runs there on the game's thread: it may read the game's state, which
   nothing else changes until the next frame. */
void osPcEndGameFrame(void);

/* The port's options that change how the game plays, which the game's code
   reads under TARGET_PC. Every player's game in an online session must play
   by the same ones, as their states must stay the same. */
#define OS_PC_OPTION_ALWAYS_NIGHT 0x1u /* Every hole in the night's colors */
#define OS_PC_OPTION_CLEAR_SKIES 0x2u /* No wind and no rain */
#define OS_PC_OPTION_EASY_SHOT 0x4u /* The swing's impact sets itself */
#define OS_PC_OPTION_TAP_IN 0x8u /* A putt within 5 feet holes itself */
#define OS_PC_OPTION_SKIP_FLIGHT 0x10u /* A skips the ball's flight */
#define OS_PC_OPTION_GBC_GOLFERS 0x20u /* Kid, Sherry, Azalea and Joe play */

/* From the platform: the options that the game plays by from the end of
   its next frame */
void osPcSetGameOptions(u32 options);
/* From the game's thread: whether an option is on */
int osPcHasGameOption(u32 option);

/* Actions that the platform asks of the game, which its thread does at the
   end of a frame */
#define OS_PC_REQUEST_UNLOCK_EVERYTHING 0x1u
void osPcRequestGameAction(u32 request);
/* From the game's thread: whether the action was asked for, once */
int osPcTakeGameRequest(u32 request);

/* The port's options of how the game draws, which change nothing of its
   state, so that each player's game may have its own, online too. The
   game's code reads them as it draws. */
#define OS_PC_DRAW_FINE_GRAIN 0x1u /* The ground's grain at a quarter of its size */
#define OS_PC_DRAW_NO_GRAIN 0x2u /* The ground without its grain */
void osPcSetDrawOptions(u32 options);
int osPcHasDrawOption(u32 option);

/* The port's Game Boy Color golfers, which the character creator edits:
   each a Game Boy character on one of the four bodies, with clubs that
   follow a stock set's, scaled to its drive. The platform sets them before
   the game boots, and the game builds their clubs at its first frame's end;
   online, every game has the host's. */
#define OS_PC_GOLFER_COUNT 4
#define OS_PC_GOLFER_NAME_SIZE 11 /* Ten letters and the NUL, as the Game Boy's */
#define OS_PC_GOLFER_DRIVE_MIN 150
#define OS_PC_GOLFER_DRIVE_MAX 400 /* The game's limit on a Game Boy club */

typedef struct {
    char name[OS_PC_GOLFER_NAME_SIZE]; /* Printable ASCII */
    u8 body; /* 0 to 3: Kid, Sherry, Azalea, Joe */
    u8 isLefty;
    s8 templateSet; /* 0 to 13: the stock character whose clubs it follows */
    s16 driveDistance; /* In yards, from the limits above */
    s8 extraPitch; /* In degrees, -5 to 5, added to each club's launch */
    s8 sideSpin; /* -100, a fade, to 100, a draw */
    s8 lieRatingLevel; /* -4 to 4: how well it plays from the rough and sand */
    s8 mishitResistance; /* -3 to 4: higher, the fewer and smaller mishits */
} OSPcGolfer;

void osPcSetGolfer(int slot, const OSPcGolfer *golfer);
void osPcGetGolfer(int slot, OSPcGolfer *golfer);

/* What the game tells the platform of itself at the end of each frame */
#define OS_PC_STATUS_EVERYTHING_UNLOCKED 0x1u /* Its save has all that the unlock grants */
#define OS_PC_STATUS_AIMING 0x2u /* The last frame let a player turn the shot's aim */
/* From the game's thread: sets a status on or off */
void osPcSetGameStatus(u32 status, int isOn);
/* From the platform: whether a status is on */
int osPcHasGameStatus(u32 status);
void osPcSetGameFrameHook(void (*hook)(void));

/* What the game tells the platform at the end of each frame of whose turn it
   is: the controller port of the player taking their turn on a hole, or -1
   for none, in the menus, between holes and on a computer's turn. Every
   online game has the same, from the same state. */
void osPcSetGolferPort(int port);
int osPcGetGolferPort(void);

/* Online: the players that the game's own menus go to the character select
   with, once, past the opening, the title and the player count, as every
   game does the same; 0 for none. The platform sets it before the game
   boots; the game takes it at the player count. */
void osPcSetMenuSkip(int playerCount);
int osPcGetMenuSkip(void);
int osPcTakeMenuSkip(void);

/* Tags that the game's display lists carry, in G_NOOP commands, for the
   port's renderer alone. Between the two, texture rectangles across the
   screen repeat their texture on into a wide screen's margins, as the
   distant scenery's strips may. */
#define PC_GFX_TAG_REPEAT_INTO_MARGINS 0x57494445u
#define PC_GFX_TAG_REPEAT_END 0x454E4421u
/* What follows, up to the next of these tags, is HUD anchored to the
   screen's left or right side: on a wide screen it moves out to that side,
   to keep its place from the screen's edge. NONE ends it. */
#define PC_GFX_TAG_HUD_LEFT 0x4855444Cu
#define PC_GFX_TAG_HUD_RIGHT 0x48554452u
#define PC_GFX_TAG_HUD_NONE 0x4855444Eu
/* What follows, up to WIDE, keeps to the N64's 4:3 screen on a wide one:
   its 3D view reaches none of the margins, as a menu's doesn't. */
/* What follows, up to the next of these tags, is sprites of the 3D view,
   such as the sun, that the game drew shift pixels to the right of where
   they belong, so that a wide screen's left margin needn't take negative
   coordinates: the port moves them back, into the margins if need be. A
   shift of 0 ends it. */
#define PC_GFX_TAG_SPRITE_SHIFT(shift) (0x53480000u | ((u32)(shift) & 0xFFFFu))
#define PC_GFX_TAG_SPRITE_SHIFT_MASK 0xFFFF0000u
#define PC_GFX_TAG_SPRITE_SHIFT_BASE 0x53480000u
/* How far the 2D parts that follow moved since the last frame, which the
   frames drawn between the two take back the rest of the way: a field and
   a signed value, the field one of PC_TWEEN_MOVE_*. The parts placed by
   the camera's turn, such as the distant scenery and the sun, keep pace
   with the camera that way. PC_TWEEN_MOVE_NONE ends them. */
#define PC_GFX_TAG_TWEEN_MOVE(field, value) \
    (0x54000000u | ((u32)(field) << 16) | ((u32)(value) & 0xFFFFu))
#define PC_GFX_TAG_TWEEN_MOVE_MASK 0xFF000000u
#define PC_GFX_TAG_TWEEN_MOVE_BASE 0x54000000u
#define PC_TWEEN_MOVE_NONE 0
#define PC_TWEEN_MOVE_X 1 /* In quarter pixels */
#define PC_TWEEN_MOVE_Y 2 /* In quarter pixels */
#define PC_TWEEN_MOVE_S 3 /* In 1/32 texels, as texture rectangles count */
/* The next G_NOOP's word is the address of the last frame's copy of the
   vertices that the next gSPVertex loads, which the frames drawn between
   the two blend toward, as the sky's are */
#define PC_GFX_TAG_TWEEN_VERTICES 0x56545758u
/* The modelview matrices that follow, up to an id of 0, belong to the
   object id: a character, a ball, the pin. The frames drawn between two of
   the game's blend each with the same object's from the last frame, in the
   order that it loaded them, so that objects move smoothly. */
#define PC_GFX_TAG_OBJECT(id) (0x4F000000u | ((u32)(id) & 0xFFFFFFu))
#define PC_GFX_TAG_OBJECT_MASK 0xFF000000u
#define PC_GFX_TAG_OBJECT_BASE 0x4F000000u
/* Set in an id that many draws share, as one object */
#define PC_GFX_TAG_OBJECT_SHARED 0x800000u
#define PC_GFX_TAG_NARROW 0x4E415257u
#define PC_GFX_TAG_WIDE 0x57494431u

#ifdef __cplusplus
}
#endif

#endif
