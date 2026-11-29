// SPDX-License-Identifier: MIT
// Minimal userspace acceptance test for the A630GPU msm-compatible client.

#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <mach/mach.h>
#include <os/log.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <unistd.h>

enum {
	kDrmGemClose = 0x09,
	kMsmGetParam = 0x40,
	kMsmGemNew = 0x42,
	kMsmGemInfo = 0x43,
	kMsmGemCpuPrep = 0x44,
	kMsmGemSubmit = 0x46,
	kMsmWaitFence = 0x47,
};

struct timespec64 {
	int64_t seconds;
	int64_t nanoseconds;
};

struct msm_param {
	uint32_t pipe;
	uint32_t param;
	uint64_t value;
	uint32_t len;
	uint32_t pad;
};

struct msm_gem_new {
	uint64_t size;
	uint32_t flags;
	uint32_t handle;
};

struct msm_gem_info {
	uint32_t handle;
	uint32_t info;
	uint64_t value;
	uint32_t len;
	uint32_t pad;
};

struct msm_gem_cpu_prep {
	uint32_t handle;
	uint32_t op;
	struct timespec64 timeout;
};

struct msm_gem_submit_cmd {
	uint32_t type;
	uint32_t submit_idx;
	uint32_t submit_offset;
	uint32_t size;
	uint32_t pad;
	uint32_t nr_relocs;
	uint64_t relocs;
};

struct msm_gem_submit_bo {
	uint32_t flags;
	uint32_t handle;
	uint64_t presumed;
};

struct msm_gem_submit {
	uint32_t flags;
	uint32_t fence;
	uint32_t nr_bos;
	uint32_t nr_cmds;
	uint64_t bos;
	uint64_t cmds;
	int32_t fence_fd;
	uint32_t queueid;
	uint64_t in_syncobjs;
	uint64_t out_syncobjs;
	uint32_t nr_in_syncobjs;
	uint32_t nr_out_syncobjs;
	uint32_t syncobj_stride;
	uint32_t pad;
};

struct msm_wait_fence {
	uint32_t fence;
	uint32_t flags;
	struct timespec64 timeout;
	uint32_t queueid;
};

struct drm_gem_close {
	uint32_t handle;
	uint32_t pad;
};

#define MSM_PARAM_CHIP_ID 0x03
#define MSM_INFO_GET_IOVA 1
#define MSM_SUBMIT_CMD_BUF 1

#define REPORT(...) do { \
	printf(__VA_ARGS__); \
	os_log(OS_LOG_DEFAULT, __VA_ARGS__); \
} while (0)

static int
call(io_connect_t connection, uint32_t selector, void *data, size_t size)
{
	size_t output = size;
	return IOConnectCallStructMethod(connection, selector, data, size,
	    data, &output);
}

static uint32_t
pkt7(uint32_t opcode, uint32_t count)
{
	uint32_t value = count ^ (count >> 4) ^ (count >> 8) ^
	    (count >> 12) ^ (count >> 16) ^ (count >> 20) ^
	    (count >> 24) ^ (count >> 28);
	uint32_t op = opcode ^ (opcode >> 4) ^ (opcode >> 8) ^
	    (opcode >> 12) ^ (opcode >> 16) ^ (opcode >> 20) ^
	    (opcode >> 24) ^ (opcode >> 28);

	return 0x70000000u | count | (((0x9669u >> (value & 0xf)) & 1u)
	    << 15) | ((opcode & 0x7fu) << 16) |
	    ((((0x9669u >> (op & 0xf)) & 1u)) << 23);
}

static int
gem_new(io_connect_t connection, uint64_t size, uint32_t *handle)
{
	struct msm_gem_new request = { .size = size };
	int result = call(connection, kMsmGemNew, &request, sizeof(request));

	if (result == 0) {
		*handle = request.handle;
	}
	return result;
}

static int
gem_iova(io_connect_t connection, uint32_t handle, uint64_t *iova)
{
	struct msm_gem_info request = {
		.handle = handle,
		.info = MSM_INFO_GET_IOVA,
	};
	int result = call(connection, kMsmGemInfo, &request, sizeof(request));

	if (result == 0) {
		*iova = request.value;
	}
	return result;
}

static int
gem_close(io_connect_t connection, uint32_t handle)
{
	struct drm_gem_close request = { .handle = handle };
	return call(connection, kDrmGemClose, &request, sizeof(request));
}

int
main(void)
{
	io_service_t service;
	io_connect_t connection = IO_OBJECT_NULL;
	struct msm_param parameter = { .param = MSM_PARAM_CHIP_ID };
	struct msm_gem_cpu_prep prep = { 0 };
	struct msm_wait_fence wait = { 0 };
	struct msm_gem_submit_bo bos[2] = { 0 };
	struct msm_gem_submit_cmd cmd = {
		.type = MSM_SUBMIT_CMD_BUF,
		.submit_idx = 0,
		.size = 5 * sizeof(uint32_t),
	};
	struct msm_gem_submit submit = {
		.nr_bos = 2,
		.nr_cmds = 1,
		.bos = (uintptr_t)bos,
		.cmds = (uintptr_t)&cmd,
	};
	uint32_t command_handle = 0, target_handle = 0;
	uint64_t command_iova = 0, target_iova = 0;
	mach_vm_address_t command_map = 0, target_map = 0;
	mach_vm_size_t command_size = 0, target_size = 0;
	uint32_t *words;
	kern_return_t kr;
	int ok = 0;

	service = IOServiceGetMatchingService(kIOMainPortDefault,
	    IOServiceMatching("A630GPU"));
	if (service == IO_OBJECT_NULL) {
		REPORT("[a630user] open=0 reason=no-service\n");
		return 1;
	}
	kr = IOServiceOpen(service, mach_task_self(), 0, &connection);
	IOObjectRelease(service);
	if (kr != KERN_SUCCESS) {
		REPORT("[a630user] open=0 reason=0x%x\n", kr);
		return 2;
	}
	if (call(connection, kMsmGetParam, &parameter, sizeof(parameter)) != 0 ||
	    parameter.value != 0x06030001ull) {
		REPORT("[a630user] open=0 reason=chip-id value=%#llx\n",
		    (unsigned long long)parameter.value);
		goto out;
	}
	if (gem_new(connection, 0x1000, &command_handle) != 0 ||
	    gem_new(connection, 0x1000, &target_handle) != 0 ||
	    gem_iova(connection, command_handle, &command_iova) != 0 ||
	    gem_iova(connection, target_handle, &target_iova) != 0) {
		REPORT("[a630user] open=1 gem=0\n");
		goto out;
	}
	kr = IOConnectMapMemory64(connection, command_handle, mach_task_self(),
	    &command_map, &command_size, kIOMapAnywhere);
	if (kr != KERN_SUCCESS) {
		REPORT("[a630user] open=1 map-cmd=0 kr=%#x\n", kr);
		goto out;
	}
	kr = IOConnectMapMemory64(connection, target_handle, mach_task_self(),
	    &target_map, &target_size, kIOMapAnywhere);
	if (kr != KERN_SUCCESS) {
		REPORT("[a630user] open=1 map-target=0 kr=%#x\n", kr);
		goto out;
	}
	words = (uint32_t *)(uintptr_t)command_map;
	words[0] = pkt7(0x3d, 4);
	words[1] = (uint32_t)(target_iova + 0x100);
	words[2] = (uint32_t)((target_iova + 0x100) >> 32);
	words[3] = 0xa6300001u;
	words[4] = 0x00000002u;
	__sync_synchronize();

	bos[0].handle = command_handle;
	bos[1].handle = target_handle;
	if (call(connection, kMsmGemSubmit, &submit, sizeof(submit)) != 0 ||
	    submit.fence == 0) {
		REPORT("[a630user] open=1 submit=0\n");
		goto out;
	}
	wait.fence = submit.fence;
	wait.timeout.seconds = 5;
	if (call(connection, kMsmWaitFence, &wait, sizeof(wait)) != 0) {
		REPORT("[a630user] open=1 fence=%u wait=0\n", submit.fence);
		goto out;
	}
	prep.handle = target_handle;
	prep.timeout.seconds = 5;
	if (call(connection, kMsmGemCpuPrep, &prep, sizeof(prep)) != 0) {
		REPORT("[a630user] open=1 fence=%u prep=0\n", submit.fence);
		goto out;
	}
	{
		volatile uint32_t *target = (volatile uint32_t *)(uintptr_t)target_map;

		__sync_synchronize();
		ok = target[0x100 / 4] == 0xa6300001u &&
		    target[0x104 / 4] == 0x00000002u;
		REPORT("[a630user] open=1 gem=1 submit=1 fence=%u "
		    "mem=%08x/%08x ok=%d\n", submit.fence,
		    target[0x100 / 4], target[0x104 / 4], ok);
	}
out:
	if (target_map != 0) {
		IOConnectUnmapMemory64(connection, target_handle,
		    mach_task_self(), target_map);
	}
	if (command_map != 0) {
		IOConnectUnmapMemory64(connection, command_handle,
		    mach_task_self(), command_map);
	}
	if (command_handle != 0) {
		(void)gem_close(connection, command_handle);
	}
	if (target_handle != 0) {
		(void)gem_close(connection, target_handle);
	}
	IOServiceClose(connection);
	return ok ? 0 : 3;
}
