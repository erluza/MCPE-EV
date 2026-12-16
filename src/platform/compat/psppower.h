#ifndef COMPAT_PSPPOWER_H
#define COMPAT_PSPPOWER_H

#ifdef __cplusplus
extern "C" {
#endif

#define PSP_POWER_CB_SUSPENDING      0x00010000
#define PSP_POWER_CB_STANDBY         0x00080000
#define PSP_POWER_CB_RESUME_COMPLETE 0x00040000

static inline int scePowerTick(int flag) { (void)flag; return 0; }
static inline int scePowerLock(int flag) { (void)flag; return 0; }
static inline int scePowerUnlock(int flag) { (void)flag; return 0; }
static inline int scePowerSetClockFrequency(int cpu, int ram, int bus) { (void)cpu; (void)ram; (void)bus; return 0; }
static inline int scePowerGetBatteryLifePercent(void) { return 100; }
static inline int scePowerIsBatteryCharging(void) { return 1; }
static inline int scePowerRegisterCallback(int slot, int cbid) { (void)slot; (void)cbid; return 0; }

#ifdef __cplusplus
}
#endif

#endif
