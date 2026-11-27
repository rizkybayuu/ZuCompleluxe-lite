#include "zc_pe_runner.h"
#include "../common/zc_platform.h"

#include <stdio.h>
#include <string.h>

#define TAG "ZC_PE_RUNNER"

static uint64_t make_gdt_desc(uint32_t base, uint32_t limit, uint8_t access, uint8_t flags) {
    uint64_t d = 0;
    d |= (uint64_t)(limit & 0xFFFFu);
    d |= (uint64_t)(base & 0xFFFFFFu) << 16;
    d |= (uint64_t)access << 40;
    d |= (uint64_t)((limit >> 16) & 0x0Fu) << 48;
    d |= (uint64_t)(flags & 0x0Fu) << 52;
    d |= (uint64_t)((base >> 24) & 0xFFu) << 56;
    return d;
}

static int setup_x86_env(uc_engine *uc, uint32_t image_base) {
    struct { uint32_t base; uint32_t size; } maps[] = {
        {ZC_GUEST_STACK_BASE, ZC_GUEST_STACK_SIZE},
        {ZC_GUEST_HEAP_BASE, ZC_GUEST_HEAP_INITIAL},
        {ZC_GUEST_GDT_BASE, 0x1000u},
        {ZC_GUEST_TEB_BASE, 0x1000u},
        {ZC_GUEST_DATA_BASE, ZC_GUEST_DATA_SIZE},
        {ZC_GUEST_PEB_BASE, 0x1000u},
        {ZC_GUEST_KUSER_BASE, 0x1000u},
        {ZC_GUEST_STUB_BASE, ZC_GUEST_STUB_SIZE},
        {ZC_GUEST_EXIT_SENTINEL, 0x1000u},
    };
    for (size_t i = 0; i < sizeof(maps) / sizeof(maps[0]); ++i) {
        uc_err err = uc_mem_map(uc, maps[i].base, maps[i].size, UC_PROT_ALL);
        if (err != UC_ERR_OK) {
            ZC_LOGE(TAG, "map region %zu (0x%08x+0x%x) failed: %s",
                    i, maps[i].base, maps[i].size, uc_strerror(err));
            return -1;
        }
    }

    uint64_t gdt[8] = {0};
    gdt[1] = make_gdt_desc(0x00000000u, 0xFFFFFu, 0x9Au, 0xCu);
    gdt[2] = make_gdt_desc(0x00000000u, 0xFFFFFu, 0x92u, 0xCu);
    gdt[3] = make_gdt_desc(ZC_GUEST_TEB_BASE, 0x00FFFu, 0x92u, 0x4u);
    uc_mem_write(uc, ZC_GUEST_GDT_BASE, gdt, sizeof(gdt));

    uc_x86_mmr gdtr = {0};
    gdtr.base = ZC_GUEST_GDT_BASE;
    gdtr.limit = sizeof(gdt) - 1u;
    uc_reg_write(uc, UC_X86_REG_GDTR, &gdtr);

    uint16_t cs = 0x08u, ds = 0x10u, fs = 0x18u;
    uc_reg_write(uc, UC_X86_REG_CS, &cs);
    uc_reg_write(uc, UC_X86_REG_DS, &ds);
    uc_reg_write(uc, UC_X86_REG_ES, &ds);
    uc_reg_write(uc, UC_X86_REG_SS, &ds);
    uc_reg_write(uc, UC_X86_REG_GS, &ds);
    uc_reg_write(uc, UC_X86_REG_FS, &fs);

    uint32_t seh_end = 0xFFFFFFFFu;
    uint32_t stack_top = ZC_GUEST_STACK_TOP;
    uint32_t stack_bot = ZC_GUEST_STACK_BASE;
    uint32_t teb_self = ZC_GUEST_TEB_BASE;
    uint32_t pid = 1000u, tid = 1001u;
    uint32_t peb_ptr = ZC_GUEST_PEB_BASE;
    uc_mem_write(uc, ZC_GUEST_TEB_BASE + 0x00u, &seh_end, 4);
    uc_mem_write(uc, ZC_GUEST_TEB_BASE + 0x04u, &stack_top, 4);
    uc_mem_write(uc, ZC_GUEST_TEB_BASE + 0x08u, &stack_bot, 4);
    uc_mem_write(uc, ZC_GUEST_TEB_BASE + 0x18u, &teb_self, 4);
    uc_mem_write(uc, ZC_GUEST_TEB_BASE + 0x20u, &pid, 4);
    uc_mem_write(uc, ZC_GUEST_TEB_BASE + 0x24u, &tid, 4);
    uc_mem_write(uc, ZC_GUEST_TEB_BASE + 0x30u, &peb_ptr, 4);

    uint32_t heap_h = 0x10000001u;
    uc_mem_write(uc, ZC_GUEST_PEB_BASE + 0x08u, &image_base, 4);
    uc_mem_write(uc, ZC_GUEST_PEB_BASE + 0x18u, &heap_h, 4);

    uint32_t esp = ZC_GUEST_STACK_TOP;
    uint32_t sentinel = ZC_GUEST_EXIT_SENTINEL;
    uc_mem_write(uc, esp, &sentinel, 4);
    uc_reg_write(uc, UC_X86_REG_ESP, &esp);

    uint8_t hlt = 0xF4;
    uc_mem_write(uc, ZC_GUEST_EXIT_SENTINEL, &hlt, 1);
    uc_mem_write(uc, ZC_GUEST_THREAD_EXIT_SENTINEL, &hlt, 1);

    uint32_t cr0 = 0x00000033u; /* PE | MP | ET | NE */
    uint32_t cr4 = 0x00000600u; /* OSFXSR | OSXMMEXCPT */
    uc_reg_write(uc, UC_X86_REG_CR0, &cr0);
    uc_reg_write(uc, UC_X86_REG_CR4, &cr4);
    return 0;
}

static void on_stub_code(uc_engine *uc, uint64_t address, uint32_t size, void *user_data) {
    (void)size;
    ZcPeRunner *runner = (ZcPeRunner *)user_data;
    if ((uint32_t)address == ZC_GUEST_EXIT_SENTINEL) {
        uint32_t eax = 0;
        uc_reg_read(uc, UC_X86_REG_EAX, &eax);
        runner->shim.stats.exit_requested = 1;
        runner->shim.stats.exit_code = eax;
        snprintf(runner->shim.stats.last_halt_reason,
                 sizeof(runner->shim.stats.last_halt_reason),
                 "OEP returned cleanly with EAX=%u", eax);
        uc_emu_stop(uc);
        return;
    }
    if ((uint32_t)address == ZC_GUEST_THREAD_EXIT_SENTINEL) {
        uint32_t eax = 0;
        uc_reg_read(uc, UC_X86_REG_EAX, &eax);
        zc_win32_on_worker_exit(&runner->shim, eax);
        uc_emu_stop(uc);
        return;
    }
    zc_win32_handle_stub_call(&runner->shim, (uint32_t)address);
}

static bool on_mem_invalid(uc_engine *uc, uc_mem_type type, uint64_t address,
                           int size, int64_t value, void *user_data) {
    (void)user_data;
    uint32_t eip = 0, esp = 0;
    uc_reg_read(uc, UC_X86_REG_EIP, &eip);
    uc_reg_read(uc, UC_X86_REG_ESP, &esp);
    ZC_LOGE(TAG, "MEM FAULT type=%d addr=0x%08llx size=%d val=0x%llx @ EIP=0x%08x ESP=0x%08x",
            (int)type, (unsigned long long)address, size, (long long)value, eip, esp);
    return false;
}

int zc_pe_runner_init(ZcPeRunner *runner, const char *exe_path,
                      const char *game_root, int trace_calls) {
    if (!runner || !exe_path || !game_root) return -1;
    memset(runner, 0, sizeof(*runner));

    uc_err err = uc_open(UC_ARCH_X86, UC_MODE_32, &runner->uc);
    if (err != UC_ERR_OK) {
        ZC_LOGE(TAG, "uc_open failed: %s", uc_strerror(err));
        return -2;
    }

    if (setup_x86_env(runner->uc, 0x00400000u) != 0) {
        uc_close(runner->uc);
        return -3;
    }

    if (zc_win32_shim_init(&runner->shim, runner->uc, game_root,
                           &runner->exe, trace_calls) != 0) {
        uc_close(runner->uc);
        return -4;
    }

    if (zc_pe_load_file(runner->uc, exe_path, 0, zc_win32_resolve_import,
                        &runner->shim, &runner->exe) != 0) {
        zc_win32_shim_destroy(&runner->shim);
        uc_close(runner->uc);
        return -5;
    }

    uc_mem_write(runner->uc, ZC_GUEST_PEB_BASE + 0x08u, &runner->exe.image_base, 4);

    uc_hook_add(runner->uc, &runner->hook_stubs, UC_HOOK_CODE,
                (void *)on_stub_code, runner,
                ZC_GUEST_STUB_BASE, ZC_GUEST_STUB_BASE + ZC_GUEST_STUB_SIZE - 1u);
    uc_hook_add(runner->uc, &runner->hook_sentinel, UC_HOOK_CODE,
                (void *)on_stub_code, runner,
                ZC_GUEST_EXIT_SENTINEL, ZC_GUEST_EXIT_SENTINEL + 0x20u);
    uc_hook_add(runner->uc, &runner->hook_mem, UC_HOOK_MEM_UNMAPPED | UC_HOOK_MEM_PROT,
                (void *)on_mem_invalid, runner, 1, 0);

    runner->current_eip = runner->exe.entry_va;
    runner->shim.threads[0].eip = runner->exe.entry_va;
    runner->shim.threads[0].esp = ZC_GUEST_STACK_TOP;
    runner->shim.threads[0].eflags = 0x202u;
    uc_reg_write(runner->uc, UC_X86_REG_EIP, &runner->current_eip);
    runner->initialized = 1;
    return 0;
}

void zc_pe_runner_set_audio_callbacks(ZcPeRunner *runner, const ZcAudioCallbacks *cb) {
    if (!runner || !runner->initialized) return;
    zc_win32_set_audio_callbacks(&runner->shim, cb);
}

int zc_pe_runner_step(ZcPeRunner *runner, uint64_t max_instructions) {
    if (!runner || !runner->initialized) return -1;
    if (runner->shim.stats.exit_requested) return 2;
    if (runner->shim.stats.halted_on_missing) return 1;

    runner->shim.sleep_requested_ms = 0;
    if (runner->shim.active_worker_count == 0) {
        zc_win32_switch_thread(&runner->shim, 0);
        uint32_t start_eip = 0;
        uc_reg_read(runner->uc, UC_X86_REG_EIP, &start_eip);
        uc_err err = uc_emu_start(runner->uc, start_eip, ZC_GUEST_EXIT_SENTINEL,
                                  0, (size_t)max_instructions);
        uc_reg_read(runner->uc, UC_X86_REG_EIP, &runner->current_eip);

        if (runner->shim.stats.halted_on_missing) return 1;
        if (runner->shim.stats.exit_requested) return 2;
        if (err != UC_ERR_OK) {
            uint32_t esp = 0;
            uc_reg_read(runner->uc, UC_X86_REG_ESP, &esp);
            ZC_LOGE(TAG, "Step fault: uc_err=%d (%s) EIP=0x%08x ESP=0x%08x api_calls=%llu",
                    (int)err, uc_strerror(err), runner->current_eip, esp,
                    (unsigned long long)runner->shim.stats.total_api_calls);
            return -2;
        }
        return 0;
    }

    uint64_t remaining = max_instructions;
    while (remaining > 0 && !runner->shim.stats.exit_requested && !runner->shim.stats.halted_on_missing) {
        uint64_t now_ms = (uint64_t)(zc_time_now_sec() * 1000.0);
        uint32_t runnable_workers = 0;
        for (uint32_t ti = 1; ti < ZC_MAX_GUEST_THREADS; ++ti) {
            ZcGuestThread *wt = &runner->shim.threads[ti];
            if (!wt->in_use || !wt->alive || wt->finished) continue;
            if (wt->blocked) {
                if (wt->wait_deadline_ms != 0 && now_ms >= wt->wait_deadline_ms) {
                    wt->blocked = 0;
                    wt->wait_timed_out = 1;
                } else {
                    continue;
                }
            }
            if (wt->sleeping) {
                if (now_ms >= wt->sleep_until_ms) {
                    wt->sleeping = 0;
                    wt->sleep_done = 1;
                } else {
                    continue;
                }
            }
            runnable_workers++;
        }

        uint64_t main_slice = (runnable_workers == 0)
                            ? remaining
                            : (remaining > 500000ULL ? 500000ULL : remaining);
        zc_win32_switch_thread(&runner->shim, 0);
        uint32_t eip0 = 0;
        uc_reg_read(runner->uc, UC_X86_REG_EIP, &eip0);
        uc_err err = uc_emu_start(runner->uc, eip0, ZC_GUEST_EXIT_SENTINEL, 0, (size_t)main_slice);
        uc_reg_read(runner->uc, UC_X86_REG_EIP, &runner->current_eip);
        if (runner->shim.threads[0].sleeping) {
            uint64_t used = 50000ULL;
            remaining = (remaining > used) ? (remaining - used) : 0;
        } else {
            remaining = (remaining > main_slice) ? (remaining - main_slice) : 0;
        }
        if (runner->shim.stats.halted_on_missing) return 1;
        if (runner->shim.stats.exit_requested) return 2;
        if (err != UC_ERR_OK) {
            uint32_t esp = 0;
            uc_reg_read(runner->uc, UC_X86_REG_ESP, &esp);
            ZC_LOGE(TAG, "Main thread fault: uc_err=%d (%s) EIP=0x%08x ESP=0x%08x",
                    (int)err, uc_strerror(err), runner->current_eip, esp);
            return -2;
        }

        if (runner->shim.active_worker_count == 0) {
            runner->shim.threads[0].sleeping = 0;
            break;
        }

        now_ms = (uint64_t)(zc_time_now_sec() * 1000.0);
        for (uint32_t ti = 1; ti < ZC_MAX_GUEST_THREADS && remaining > 0; ++ti) {
            ZcGuestThread *wt = &runner->shim.threads[ti];
            if (!wt->in_use || !wt->alive || wt->finished) continue;
            if (wt->blocked) {
                if (wt->wait_deadline_ms != 0 && now_ms >= wt->wait_deadline_ms) {
                    wt->blocked = 0;
                    wt->wait_timed_out = 1;
                } else {
                    continue;
                }
            }
            if (wt->sleeping) {
                if (now_ms >= wt->sleep_until_ms) {
                    wt->sleeping = 0;
                    wt->sleep_done = 1;
                } else {
                    continue;
                }
            }

            uint64_t worker_slice = remaining > 500000ULL ? 500000ULL : remaining;
            zc_win32_switch_thread(&runner->shim, ti);
            uint32_t weip = 0;
            uc_reg_read(runner->uc, UC_X86_REG_EIP, &weip);
            uc_err werr = uc_emu_start(runner->uc, weip, ZC_GUEST_EXIT_SENTINEL, 0, (size_t)worker_slice);
            if (wt->blocked || wt->sleeping) {
                uint64_t used = 50000ULL;
                remaining = (remaining > used) ? (remaining - used) : 0;
            } else {
                remaining = (remaining > worker_slice) ? (remaining - worker_slice) : 0;
            }
            if (runner->shim.stats.halted_on_missing) {
                zc_win32_switch_thread(&runner->shim, 0);
                return 1;
            }
            if (runner->shim.stats.exit_requested) {
                zc_win32_switch_thread(&runner->shim, 0);
                return 2;
            }
            if (werr != UC_ERR_OK) {
                uint32_t wesp = 0, bad_eip = 0;
                uc_reg_read(runner->uc, UC_X86_REG_EIP, &bad_eip);
                uc_reg_read(runner->uc, UC_X86_REG_ESP, &wesp);
                ZC_LOGE(TAG, "Worker thread %u fault: uc_err=%d (%s) EIP=0x%08x ESP=0x%08x",
                        ti, (int)werr, uc_strerror(werr), bad_eip, wesp);
                zc_win32_on_worker_exit(&runner->shim, 1);
            }
        }

        if (runner->shim.threads[0].sleeping) {
            runner->shim.threads[0].sleeping = 0;
            runner->shim.threads[0].sleep_done = 1;
        }
    }

    zc_win32_switch_thread(&runner->shim, 0);
    uc_reg_read(runner->uc, UC_X86_REG_EIP, &runner->current_eip);
    return 0;
}

int zc_pe_runner_run(ZcPeRunner *runner, uint64_t max_instructions) {
    if (!runner || !runner->initialized) return -1;
    runner->current_eip = runner->exe.entry_va;
    int rc = zc_pe_runner_step(runner, max_instructions);

    uint32_t esp = 0;
    uc_reg_read(runner->uc, UC_X86_REG_ESP, &esp);
    ZC_LOGI(TAG, "Emulation ended: step_rc=%d EIP=0x%08x ESP=0x%08x api_calls=%llu frames=%llu",
            rc, runner->current_eip, esp,
            (unsigned long long)runner->shim.stats.total_api_calls,
            (unsigned long long)runner->shim.frames_presented);
    return rc;
}

void zc_pe_runner_push_mouse(ZcPeRunner *runner, int32_t x, int32_t y,
                             uint32_t message, uint32_t wparam) {
    if (!runner || !runner->initialized) return;
    zc_win32_push_mouse(&runner->shim, x, y, message, wparam);
}

void zc_pe_runner_push_key(ZcPeRunner *runner, uint32_t vk, int down) {
    if (!runner || !runner->initialized) return;
    zc_win32_push_key(&runner->shim, vk, down);
}

int zc_pe_runner_copy_frame(ZcPeRunner *runner, uint32_t *out_rgba, uint32_t max_pixels,
                            uint32_t *out_w, uint32_t *out_h, uint64_t *out_frame_id) {
    if (!runner || !runner->initialized) return -1;
    return zc_win32_copy_framebuffer(&runner->shim, out_rgba, max_pixels,
                                     out_w, out_h, out_frame_id);
}

void zc_pe_runner_destroy(ZcPeRunner *runner) {
    if (!runner || !runner->initialized) return;
    zc_win32_shim_destroy(&runner->shim);
    zc_pe_free(&runner->exe);
    if (runner->uc) uc_close(runner->uc);
    memset(runner, 0, sizeof(*runner));
}
