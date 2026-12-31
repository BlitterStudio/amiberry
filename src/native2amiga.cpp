/*
* UAE - The Un*x Amiga Emulator
*
* Call Amiga Exec functions outside the main UAE thread.
*
* Copyright 1999 Patrick Ohly
*
* Uses the EXTER interrupt that is setup in filesys.c
* and needs thread support.
*/

#include "sysconfig.h"
#include "sysdeps.h"

#include <atomic>
#include <initializer_list>

#include "threaddep/thread.h"
#include "autoconf.h"
#include "traps.h"
#include "native2amiga.h"

smp_comm_pipe native2amiga_pending;
static uae_sem_t n2asem = 0;
static std::atomic<unsigned> native_message_generation;

/*
* to be called when setting up the hardware
*/

void native2amiga_install (void)
{
	init_comm_pipe (&native2amiga_pending, 300, 2);
	// Create exactly once: uae_sem_init() on an already-created semaphore
	// SIGNALS it (count++) instead of resetting. native2amiga_install() runs
	// again on every quit-to-GUI restart (real_main2 inside the restart loop)
	// and n2asem is never destroyed, so re-initializing would inflate this
	// mutex above 1 and break the mutual exclusion uae_Cause() relies on.
	if (!n2asem)
		uae_sem_init (&n2asem, 0, 1);
}

void native2amiga_pause(void)
{
	auto &pipe = native2amiga_pending;
	if (!pipe.lock)
		return;
	uae_sem_wait(&pipe.lock);
	if (!(native_message_generation.load() & 1))
		++native_message_generation;
	if (pipe.writer_waiting) {
		pipe.writer_waiting = 0;
		uae_sem_post(&pipe.writer_wait);
	}
	uae_sem_post(&pipe.lock);
	// A producer that published before the pause may still be delivering its
	// wakeup. Let it finish before resetting the guest's pending interrupts.
	uae_sem_wait(&n2asem);
	uae_sem_post(&n2asem);
}

void native2amiga_reset(void)
{
	auto &pipe = native2amiga_pending;
	if (!pipe.lock)
		return;
	uae_sem_wait(&pipe.lock);
	pipe.rdp = pipe.wrp = 0;
	if (native_message_generation.load() & 1)
		++native_message_generation;
	uae_sem_post(&pipe.lock);
}

/*
* to be called when the Amiga boots, i.e. by filesys_diagentry()
*/
void native2amiga_startup (void)
{
}

int native2amiga_isfree (void)
{
	return comm_pipe_has_data (&native2amiga_pending) == 0;
}

#ifdef SUPPORT_THREADS

void uae_nativesem_wait(void)
{
	uae_sem_wait(&n2asem);
}
void uae_nativesem_post(void)
{
	uae_sem_post(&n2asem);
}

// Reserve and publish one complete message. During reset, readers must be
// able to finish an already published message without a writer needing the
// stopped guest to make room for the rest of it.
static bool queue_native_message(std::initializer_list<uae_pt> fields)
{
	const auto generation = native_message_generation.load();
	if (generation & 1)
		return false;
	auto &pipe = native2amiga_pending;
	uae_nativesem_wait();
	uae_sem_wait(&pipe.lock);
	while (generation == native_message_generation.load()) {
		const int slots = (pipe.rdp - pipe.wrp - 1 + pipe.size) % pipe.size;
		if (slots >= static_cast<int>(fields.size())) {
			int pos = pipe.wrp;
			for (auto field : fields) {
				pipe.data[pos] = field;
				pos = (pos + 1) % pipe.size;
			}
			pipe.wrp = pos;
			maybe_wake_reader(&pipe, 1);
			uae_sem_post(&pipe.lock);
			do_uae_int_requested();
			uae_nativesem_post();
			return true;
		}
		pipe.writer_waiting = 1;
		uae_sem_post(&pipe.lock);
		uae_sem_wait(&pipe.writer_wait);
		uae_sem_wait(&pipe.lock);
	}
	uae_sem_post(&pipe.lock);
	uae_nativesem_post();
	return false;
}

static uae_pt msg_value(uae_u32 value)
{
	uae_pt field{};
	field._u32 = value;
	return field;
}

static uae_pt msg_pointer(void *value)
{
	uae_pt field{};
	field.pv = value;
	return field;
}

void uae_Cause(uaecptr interrupt)
{
	queue_native_message({msg_value(3), msg_value(interrupt)});
}

void uae_ReplyMsg(uaecptr msg)
{
	queue_native_message({msg_value(2), msg_value(msg)});
}

void uae_PutMsg(uaecptr port, uaecptr msg)
{
	queue_native_message({msg_value(1), msg_value(port), msg_value(msg)});
}

void uae_Signal(uaecptr task, uae_u32 mask)
{
	queue_native_message({msg_value(0), msg_value(task), msg_value(mask)});
}

void uae_Signal_with_Func(uaecptr task, uae_u32 mask, UAE_PROCESSED state)
{
	queue_native_message({msg_value(0x80), msg_pointer((void*)state), msg_value(task), msg_value(mask)});
}

void uae_NotificationSend(uaecptr port, uaecptr nr, uae_u32 id)
{
	queue_native_message({msg_value(4), msg_value(port), msg_value(nr), msg_value(id)});
}

void uae_ShellExecute(TCHAR *command)
{
	TCHAR *cmd = my_strdup(command);
	if (!queue_native_message({msg_value(5), msg_pointer(cmd)}))
		xfree(cmd);
}

void uae_ShellExecute2(uae_u32 id)
{
	queue_native_message({msg_value(6), msg_value(id)});
}

void uae_ClockSync(void)
{
	queue_native_message({msg_value(7), msg_value(0)});
}

#endif

uaecptr uae_AllocMem (TrapContext *ctx, uae_u32 size, uae_u32 flags, uaecptr sysbase)
{
	trap_set_dreg(ctx, 0, size);
	trap_set_dreg(ctx, 1, flags);
	return CallLib(ctx, sysbase, -198); /* AllocMem */
}

void uae_FreeMem (TrapContext *ctx, uaecptr memory, uae_u32 size, uaecptr sysbase)
{
	trap_set_dreg(ctx, 0, size);
	trap_set_areg(ctx, 1, memory);
	CallLib(ctx, sysbase, -0xD2); /* FreeMem */
}
