/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 * Licensed under the GNU General Public License, version 2 or (at your option) any later version: see LICENSE. */

// Commands: submitting turns and their chunks, the barriers between kinds of work, passes (ended for a
// moment by work that can't go inside one), draws, dispatches and their descriptor sets.

#include "vk.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

// ---- Turns

bool gvkTurnsStart(struct VkDev* d) {
	for (int i = 0; i < TURNS; ++i) {
		struct Turn* t = &d->turns[i];
		VkCommandPoolCreateInfo const pool = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL, VK_COMMAND_POOL_CREATE_TRANSIENT_BIT, d->family };
		VkFenceCreateInfo const fence = { VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, NULL, 0 };
		if (d->vk.CreateCommandPool(d->device, &pool, NULL, &t->pool) != VK_SUCCESS ||
		    d->vk.CreateFence(d->device, &fence, NULL, &t->fence) != VK_SUCCESS) {
			return false;
		}
	}
	d->serial = d->turns[0].serial = 1;
	d->chunk = 1;
	// Like every chunk, the first one starts by waiting for earlier work, including the early command
	// buffer's clears of new textures. Synchronization validation flagged it when this was missing.
	d->barrierStages = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
	d->vertexOwed = true;
	return true;
}

static void collect(struct VkDev* d, struct Turn* t) {
	for (int i = 0; i < t->garbageCount; ++i) {
		struct Garbage* g = &t->garbage[i];
		switch (g->kind) {
		case GARBAGE_BUFFER:
			gvkBufferFree(d, g->object);
			free(g->object);
			break;
		case GARBAGE_TEXTURE:
			gvkTextureFree(d, g->object);
			break;
		case GARBAGE_FRAMEBUFFER:
			d->vk.DestroyFramebuffer(d->device, (VkFramebuffer) g->handle, NULL);
			break;
		case GARBAGE_PIPELINE:
			d->vk.DestroyPipeline(d->device, (VkPipeline) g->handle, NULL);
			break;
		case GARBAGE_PROGRAM:
			gvkProgramFree(d, g->object);
			break;
		case GARBAGE_QUERIES:
			d->vk.DestroyQueryPool(d->device, (VkQueryPool) g->handle, NULL);
			break;
		case GARBAGE_DESCRIPTOR_POOL:
			d->vk.DestroyDescriptorPool(d->device, (VkDescriptorPool) g->handle, NULL);
			break;
		}
	}
	t->garbageCount = 0;
}

void gvkTurnsFree(struct VkDev* d) {
	for (int i = 0; i < TURNS; ++i) {
		struct Turn* t = &d->turns[i];
		collect(d, t);
		free(t->garbage);
		for (int k = 0; k < t->streamCount; ++k) {
			gvkBufferFree(d, t->streams[k]);
			free(t->streams[k]);
		}
		free(t->streams);
		for (int k = 0; k < t->poolCount; ++k) {
			d->vk.DestroyDescriptorPool(d->device, t->pools[k], NULL);
		}
		free(t->pools);
		if (t->pool) {
			d->vk.DestroyCommandPool(d->device, t->pool, NULL);
		}
		free(t->buffers);
		if (t->fence) {
			d->vk.DestroyFence(d->device, t->fence, NULL);
		}
		memset(t, 0, sizeof *t);
	}
	gvkKeptFree(d);
}

// Queues an object to be destroyed once this turn and every earlier one have finished.
void gvkGarbage(struct VkDev* d, int kind, void* object, uint64_t handle) {
	struct Turn* t = &d->turns[d->turn];
	if (t->garbageCount == t->garbageCapacity) {
		int const n = t->garbageCapacity ? t->garbageCapacity * 2 : 64;
		struct Garbage* more = realloc(t->garbage, (size_t) n * sizeof *more);
		if (!more) {
			gfxLog(&d->base, "out of memory: an object is kept");
			return;
		}
		t->garbage = more, t->garbageCapacity = n;
	}
	t->garbage[t->garbageCount++] = (struct Garbage) { kind, object, handle };
}

static VkCommandBuffer take(struct VkDev* d) {
	struct Turn* t = &d->turns[d->turn];
	if (t->buffersUsed == t->bufferCount) {
		VkCommandBuffer* more = realloc(t->buffers, (size_t) (t->bufferCount + 1) * sizeof *more);
		VkCommandBufferAllocateInfo const info = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, t->pool, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
		if (more) {
			t->buffers = more;
		}
		if (!more || d->vk.AllocateCommandBuffers(d->device, &info, &t->buffers[t->bufferCount]) != VK_SUCCESS) {
			gfxFail(&d->base, "no command buffer");
			return VK_NULL_HANDLE;
		}
		++t->bufferCount;
	}
	VkCommandBuffer const cb = t->buffers[t->buffersUsed++];
	VkCommandBufferBeginInfo const begin = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, NULL };
	d->vk.BeginCommandBuffer(cb, &begin);
	return cb;
}

// ---- Layouts
//
// A texture is kept in the layout its current use needs, Vulkan's optimal layout for that use, because
// Qualcomm's driver only compresses an image (UBWC) and fast-clears it in those layouts (see its game
// developer guide, 80-78185-2). A texture changes layout when the next command needs a different one,
// in the barrier gfx puts before that command anyway, which is always outside a pass. So a pass begins
// at its first draw, after whatever that draw samples has changed layout. A copy into a texture that
// runs ahead of the chunk's commands leaves it in the layout it's used in next. A pass's targets that
// can be sampled move to their sampled layout at the next barrier after the pass ends.
//
// A storage texture stays in the general layout because Adreno doesn't compress those, and so does a
// target the pass also samples. A target the pass's draws read where they draw (framebuffer fetch) is
// in the local read layout from then until the pass ends. A core's image keeps the layout the core
// gave it.

VkImageLayout gvkLayoutFor(const struct VkTex* t, int use) {
	if (t->fixed) {
		return t->layout;
	}
	if (use == USE_PRESENT) {
		return VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
	}
	if ((t->usage & GFX_TEXTURE_STORAGE) || use == USE_GENERAL || use == USE_STORAGE) {
		return VK_IMAGE_LAYOUT_GENERAL;
	}
	switch (use) {
	case USE_SAMPLED:
		return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	case USE_TARGET:
		return gfxFormatIsDepth(t->format) ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	case USE_FROM:
		return VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	case USE_LOCAL_READ:
		return VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR;
	default:
		return VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	}
}

// Returns the layout a texture is most likely used in after a copy into it: the sampled layout if it
// can be sampled, otherwise the target layout if it's a target.
static VkImageLayout restingLayout(const struct VkTex* t) {
	return gvkLayoutFor(t, t->usage & GFX_TEXTURE_SAMPLED ? USE_SAMPLED : t->usage & GFX_TEXTURE_TARGET ? USE_TARGET : USE_INTO);
}

void gvkForgetPending(struct VkDev* d, const struct VkTex* t) {
	for (int i = 0; i < d->pendingCount; ++i) {
		if (d->pending[i] == t) {
			d->pending[i--] = d->pending[--d->pendingCount];
		}
	}
}

// Returns the accesses an image can have in a layout. This is Vulkan's own list, which the validation
// layer's best practices checks barriers against, and the general layout allows any. Presenting isn't a
// device access, because the semaphore makes the writes visible to it.
static VkAccessFlags accessesIn(VkImageLayout layout) {
	switch (layout) {
	case VK_IMAGE_LAYOUT_UNDEFINED:
	case VK_IMAGE_LAYOUT_PRESENT_SRC_KHR:
		return 0;
	case VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL:
		return VK_ACCESS_TRANSFER_READ_BIT;
	case VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL:
		return VK_ACCESS_TRANSFER_WRITE_BIT;
	case VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL:
		return VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
	case VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL:
		return VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
	case VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL:
		return VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
	case VK_IMAGE_LAYOUT_RENDERING_LOCAL_READ_KHR:
		return VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
		       VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT | VK_ACCESS_INPUT_ATTACHMENT_READ_BIT;
	default:
		return VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
	}
}

// Adds a layout change that makes what was written to the image in its old layout visible in the new
// one. gvkBarrier widens its stage masks to cover these accesses.
static void addTransition(VkImageMemoryBarrier* images, uint32_t* count, struct VkTex* t, VkImageLayout to) {
	VkAccessFlags const writes = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
	                             VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_MEMORY_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT;
	images[(*count)++] = (VkImageMemoryBarrier) { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, accessesIn(t->layout) & writes, accessesIn(to), t->layout, to,
		                                          VK_QUEUE_FAMILY_IGNORED, VK_QUEUE_FAMILY_IGNORED, t->image, { t->aspect, 0, 1, 0, 1 } };
	t->layout = to;
}

// The stages that make or take these accesses. Images are sampled in fragment and compute programs, and
// in vertex programs too once one reads more than its vertices.
static VkPipelineStageFlags stagesOf(const struct VkDev* d, VkAccessFlags a) {
	VkPipelineStageFlags s = 0;
	if (a & (VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT)) {
		s |= VK_PIPELINE_STAGE_TRANSFER_BIT;
	}
	if (a & (VK_ACCESS_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT)) {
		s |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
	}
	if (a & (VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT)) {
		s |= VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	}
	if (a & VK_ACCESS_INPUT_ATTACHMENT_READ_BIT) {
		s |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
	}
	if (a & (VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT)) {
		s |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | (d->vertexReads ? VK_PIPELINE_STAGE_VERTEX_SHADER_BIT : 0);
	}
	return s;
}

// Records the barrier before a command on cb. If wanted (as gfx does between kinds of work), the command
// waits for the work before it. Its textures move to the layouts it needs, and on the chunk's command
// buffer the pending layout changes happen too. Records nothing if neither is needed.
//
// next is the stages of the work the barrier comes before (GVK_FRAGMENT_STAGES for a pass, which adds its
// vertex stages only when they need to wait), or 0 for a barrier that waits for everything before it in
// every stage after it. On the chunk's command buffer the barrier waits only for the stages used since
// its last barrier, which keeps the chain to everything earlier. The early command buffer's barriers and
// those for other parties (a core, a frontend) stay whole.
void gvkBarrier(struct VkDev* d, VkCommandBuffer cb, const struct VkUse* uses, int n, bool wanted, VkPipelineStageFlags next) {
	VkImageMemoryBarrier images[ATTACHMENTS + GFX_BINDINGS_MAX + PENDING_MAX];
	uint32_t count = 0;
	for (int i = 0; i < n; ++i) {
		struct VkTex* t = uses[i].t;
		gvkForgetPending(d, t);
		if (t && !t->fixed && t->layout != uses[i].layout) {
			addTransition(images, &count, t, uses[i].layout);
		}
	}
	if (cb == d->cb) {
		for (int i = 0; i < d->pendingCount; ++i) {
			VkImageLayout const to = restingLayout(d->pending[i]);
			if (d->pending[i]->layout != to) {
				addTransition(images, &count, d->pending[i], to);
			}
		}
		d->pendingCount = 0;
	}
	if (!count && !wanted) {
		return;
	}
	VkPipelineStageFlags src = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, dst = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
	if (cb == d->cb && next) {
		// With nothing recorded since the last barrier, this one waits for what that one did.
		src = d->barrierStages ? d->barrierStages : d->lastBarrierStages ? d->lastBarrierStages : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
		dst = next;
		if ((next & GVK_FRAGMENT_STAGES) && (d->vertexOwed || (count && d->vertexReads))) {
			dst |= GVK_VERTEX_STAGES;
		}
		for (uint32_t i = 0; i < count; ++i) {
			src |= stagesOf(d, images[i].srcAccessMask);
			dst |= stagesOf(d, images[i].dstAccessMask);
		}
	}
	VkMemoryBarrier const m = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT };
	d->vk.CmdPipelineBarrier(cb, src, dst, 0, wanted ? 1u : 0u, &m, 0, NULL, count, images);
	if (cb == d->cb && wanted) {
		d->lastBarrierStages = src;
		d->barrierStages = 0;
		if (dst & VK_PIPELINE_STAGE_VERTEX_SHADER_BIT) {
			d->vertexOwed = false;
		}
	}
}

void gvkFullBarrier(struct VkDev* d, VkCommandBuffer cb) {
	gvkBarrier(d, cb, NULL, 0, true, 0);
}

// For work a barrier was recorded for that then couldn't be recorded itself (its pipeline or framebuffer
// couldn't be made). The barrier held back only that work's stages, so the next one waits again for what
// this one waited for.
static void barrierUnused(struct VkDev* d) {
	d->barrierStages |= d->lastBarrierStages ? d->lastBarrierStages : VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
}

// Returns the chunk's command buffer, beginning it (with nothing bound) if it hasn't been yet.
VkCommandBuffer gvkMain(struct VkDev* d) {
	if (!d->cb) {
		d->cb = take(d);
		memset(&d->bound, 0, sizeof d->bound);
	}
	return d->cb;
}

// Returns the early command buffer, which runs before the chunk's and starts by waiting for what was
// submitted before.
static VkCommandBuffer early(struct VkDev* d) {
	if (!d->early) {
		d->early = take(d);
		gvkFullBarrier(d, d->early);
	}
	return d->early;
}

// ---- Ending the pass for a moment and starting it again

// Imagination Technologies' PCI vendor ID, which PowerVR GPUs report
enum { VENDOR_IMAGINATION = 0x1010 };

static void suspend(struct VkDev* d) {
	if (d->pass.active) {
		if (d->dynamicRendering) {
			d->vk.CmdEndRendering(d->cb);
		} else {
			d->vk.CmdEndRenderPass(d->cb);
		}
		d->pass.active = false;
		// What follows waits for the pass. Its targets are images a vertex program may read, and its
		// draws may have stored to buffers.
		d->barrierStages |= GVK_PASS_STAGES;
		if (d->vertexReads || d->passStores) {
			d->vertexOwed = true;
		}
		d->passStores = false;
		// The resumed pass may need a different pipeline, and its textures may be in other layouts by
		// then, so the program's descriptors are checked again and the changed ones pushed. Push
		// constants stay bound across passes.
		d->bound.pipeline[0] = VK_NULL_HANDLE;
		d->bound.slotsVersion[0] = d->slotsVersion - 1;
		d->bound.viewport = d->bound.scissor = false;
		// On PowerVR all the dynamic state is set again in the resumed pass, though Vulkan keeps it. No driver
		// is known to lose it: this stays while a report of flicker on a PowerVR GPU, around passes ended and
		// resumed like this, waits to be tried on one.
		if (d->properties.vendorID == VENDOR_IMAGINATION) {
			d->bound.blendColor = d->bound.stencilReference = d->bound.depthBias = false;
			d->bound.set.known = 0;
		}
	}
}

static VkClearValue clearOf(const struct VkTex* t, const float value[4]) {
	VkClearValue v;
	if (gfxFormatIsDepth(t->format)) {
		v.depthStencil = (VkClearDepthStencilValue) { value[0], (uint32_t) value[1] };
	} else {
		for (int i = 0; i < 4; ++i) {
			if (gvkInteger(t->format)) {
				v.color.uint32[i] = (uint32_t) value[i];
			} else {
				v.color.float32[i] = value[i];
			}
		}
	}
	return v;
}

// Begins the Vulkan render pass on the targets, starting the way the pass says or, when resuming, with
// what was already drawn. The targets and uses (what the draw samples) change to their layouts first.
static bool activate(struct VkDev* d, const struct VkUse* uses, int n) {
	VkCommandBuffer cb = gvkMain(d);
	bool const resume = d->pass.begun;
	struct VkUse all[FRAMEBUFFER_VIEWS + GFX_BINDINGS_MAX];
	int count = 0;
	for (int i = 0; i < n; ++i) {
		all[count++] = uses[i];
	}
	for (int i = 0; i < ATTACHMENTS; ++i) {
		struct VkTex* t = d->pass.textures[i];
		if (t) {
			// Without dynamic rendering, an input attachment that's also drawn into is in the general layout.
			int const local = d->dynamicRendering ? USE_LOCAL_READ : USE_GENERAL;
			int const use = (d->pass.general >> i) & 1 ? USE_GENERAL : (d->pass.local >> i) & 1 ? local : USE_TARGET;
			all[count++] = (struct VkUse) { t, gvkLayoutFor(t, use) };
		}
	}
	for (int c = 0; c < GFX_TARGETS_MAX; ++c) {
		if (d->pass.resolves[c]) {
			all[count++] = (struct VkUse) { d->pass.resolves[c], gvkLayoutFor(d->pass.resolves[c], USE_TARGET) };
		}
	}
	gvkBarrier(d, cb, all, count, d->barrierStages != 0, GVK_FRAGMENT_STAGES);
	d->pass.begun = true;
	if (resume && d->pass.discards && !d->pass.warned) {
		gfxLog(&d->base, "a pass with a discarded target went on after something outside it: what it drew there is lost");
		d->pass.warned = true;
	}
	uint8_t loads[ATTACHMENTS], stores[ATTACHMENTS];
	VkClearValue clears[ATTACHMENTS];
	VkImageView views[FRAMEBUFFER_VIEWS] = { VK_NULL_HANDLE };
	for (int i = 0; i < ATTACHMENTS; ++i) {
		struct VkTex* t = d->pass.textures[i];
		struct GfxTarget const* target = i < GFX_TARGETS_MAX ? &d->pass.desc.colors[i] : &d->pass.desc.depth;
		views[i] = t ? t->view : VK_NULL_HANDLE;
		loads[i] = (uint8_t) (t && !resume ? target->load : GFX_LOAD);
		stores[i] = t && target->discard;
		if (t) {
			t->used = d->chunk;
			clears[i] = clearOf(t, target->clear);
		}
	}
	for (int c = 0; c < GFX_TARGETS_MAX; ++c) {
		if (d->pass.resolves[c]) {
			d->pass.resolves[c]->used = d->chunk;
			views[ATTACHMENTS + c] = d->pass.resolves[c]->view;
		}
	}
	VkRect2D const area = d->pass.area;
	if (d->dynamicRendering) {
		static const VkAttachmentLoadOp ops[] = { [GFX_LOAD] = VK_ATTACHMENT_LOAD_OP_LOAD, [GFX_CLEAR] = VK_ATTACHMENT_LOAD_OP_CLEAR,
			                                      [GFX_DISCARD] = VK_ATTACHMENT_LOAD_OP_DONT_CARE };
		VkRenderingAttachmentInfo attachments[ATTACHMENTS];
		uint32_t colors = 0;
		for (int i = 0; i < ATTACHMENTS; ++i) {
			if (d->pass.textures[i]) {
				struct VkTex const* r = i < GFX_TARGETS_MAX ? d->pass.resolves[i] : NULL;
				attachments[i] = (VkRenderingAttachmentInfo) { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, NULL, views[i], d->pass.textures[i]->layout,
					                                           r ? VK_RESOLVE_MODE_AVERAGE_BIT : VK_RESOLVE_MODE_NONE, r ? r->view : VK_NULL_HANDLE,
					                                           r ? r->layout : VK_IMAGE_LAYOUT_UNDEFINED,
					                                           ops[loads[i] <= GFX_DISCARD ? loads[i] : 0],
					                                           stores[i] ? VK_ATTACHMENT_STORE_OP_DONT_CARE : VK_ATTACHMENT_STORE_OP_STORE, clears[i] };
				colors += i < GFX_TARGETS_MAX;
			}
		}
		struct VkTex const* depth = d->pass.textures[GFX_TARGETS_MAX];
		VkRenderingInfo const info = { VK_STRUCTURE_TYPE_RENDERING_INFO, NULL, 0, area, 1, 0, colors, attachments,
			                           depth ? &attachments[GFX_TARGETS_MAX] : NULL,
			                           depth && gfxFormatHasStencil(depth->format) ? &attachments[GFX_TARGETS_MAX] : NULL };
		d->vk.CmdBeginRendering(cb, &info);
	} else {
		struct PassKey key;
		memset(&key, 0, sizeof key);
		// Clear values go up to the last attachment that clears, and there are none if nothing clears.
		VkClearValue ordered[ATTACHMENTS];
		uint32_t count = 0, clearing = 0;
		for (int i = 0; i < ATTACHMENTS; ++i) {
			struct VkTex const* t = d->pass.textures[i];
			key.formats[i] = t ? t->vkFormat : VK_FORMAT_UNDEFINED;
			key.loads[i] = t ? loads[i] : 0, key.stores[i] = stores[i];
			key.general |= (uint8_t) (t && t->layout == VK_IMAGE_LAYOUT_GENERAL ? 1u << i : 0u);
			if (i < GFX_TARGETS_MAX) {
				key.resolves[i] = d->pass.resolves[i] ? d->pass.resolves[i]->vkFormat : VK_FORMAT_UNDEFINED;
			}
			if (t) {
				ordered[count++] = clears[i];
				clearing = loads[i] == GFX_CLEAR ? count : clearing;
			}
		}
		key.samples = (uint8_t) d->pass.layout.samples;
		key.fetch = (uint8_t) (d->pass.local & ((1u << GFX_TARGETS_MAX) - 1));
		VkRenderPass const pass = gvkRenderPass(d, &key);
		VkFramebuffer const framebuffer = pass ? gvkFramebuffer(d, pass, views, d->pass.width, d->pass.height) : VK_NULL_HANDLE;
		if (!framebuffer) {
			barrierUnused(d);
			return false;
		}
		VkRenderPassBeginInfo const info = { VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO, NULL, pass, framebuffer, area, clearing, clearing ? ordered : NULL };
		d->vk.CmdBeginRenderPass(cb, &info, VK_SUBPASS_CONTENTS_INLINE);
	}
	d->pass.active = true;
	d->pass.unordered = false;
	d->pass.fetched = 0;
	d->bound.dynamic = false;
	return true;
}

// ---- Submission

// Every call that records into a command buffer
#define RECORDED(X) \
	X(CmdBeginRenderPass) X(CmdEndRenderPass) X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdPushConstants) \
	X(CmdBindVertexBuffers) X(CmdBindIndexBuffer) X(CmdDraw) X(CmdDrawIndexed) X(CmdDispatch) X(CmdSetViewport) \
	X(CmdSetScissor) X(CmdSetBlendConstants) X(CmdSetStencilReference) X(CmdSetDepthBias) X(CmdClearAttachments) \
	X(CmdPipelineBarrier) X(CmdCopyBuffer) X(CmdCopyBufferToImage) X(CmdCopyImageToBuffer) X(CmdCopyImage) \
	X(CmdBlitImage) X(CmdResolveImage) X(CmdClearColorImage) X(CmdClearDepthStencilImage) X(CmdResetQueryPool) \
	X(CmdWriteTimestamp) X(CmdPushDescriptorSetKHR) X(CmdBeginRendering) X(CmdEndRendering) \
	X(CmdSetStencilCompareMask) X(CmdSetStencilWriteMask) X(CmdSetCullMode) X(CmdSetFrontFace) \
	X(CmdSetPrimitiveTopology) X(CmdSetDepthTestEnable) X(CmdSetDepthWriteEnable) X(CmdSetDepthCompareOp) \
	X(CmdSetStencilTestEnable) X(CmdSetStencilOp) X(CmdBindVertexBuffers2) X(CmdSetDepthBiasEnable) \
	X(CmdSetColorBlendEnableEXT) X(CmdSetColorBlendEquationEXT) X(CmdSetColorWriteMaskEXT)

static VKAPI_ATTR void VKAPI_CALL recordNothing(void) {
}

// Takes the device as lost. Nothing is recorded for it from now on: a driver may crash there, with no memory for
// a command buffer to grow (Turnip's vkCmdDrawIndexed followed a null pointer). gfx itself goes on as before,
// turn after turn, so that what was to be freed is.
void gvkLose(struct VkDev* d, const char* why, VkResult result) {
	if (d->base.lost) {
		return;
	}
	gfxLose(&d->base, why, (int) result);
#define NOTHING(name) d->vk.name = d->vk.name ? (PFN_vk##name) recordNothing : NULL;
	RECORDED(NOTHING)
#undef NOTHING
}

// Waits for a turn's work, if it was submitted. A lost device's waits end too, as Vulkan has it.
static void turnWait(struct VkDev* d, struct Turn* t) {
	if (!t->submitted) {
		return;
	}
	VkResult const r = d->vk.WaitForFences(d->device, 1, &t->fence, VK_TRUE, UINT64_MAX);
	t->submitted = false;
	if (r != VK_SUCCESS || gfxLoseNow(&d->base)) {
		gvkLose(d, "the GPU never finished its work", r);
	}
}

// Submits the chunk. The turn's last chunk goes with the turn's fence, and then the next turn's
// resources are made ready once the last work that used them is done.
static void submit(struct VkDev* d, bool last) {
	suspend(d);
	struct Turn* t = &d->turns[d->turn];
	if (last) {
		// Makes what readbacks wrote visible to the CPU.
		VkMemoryBarrier const host = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, VK_ACCESS_MEMORY_WRITE_BIT, VK_ACCESS_HOST_READ_BIT };
		d->vk.CmdPipelineBarrier(gvkMain(d), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, NULL, 0, NULL);
	}
	if (!d->cb && !d->early && !(last && (d->waitNext || d->signalCount))) {
		return;
	}
	// A core's later work waits for this work, which draws from the core's images.
	if (d->core) {
		gvkFullBarrier(d, d->cb ? d->cb : d->early);
	}
	// The first submission after an image is acquired waits for it, and for whatever a core asked for
	// (its semaphores, with its command buffers running first). The turn's last submission signals what
	// it was asked to: that the image is drawn, for the present, or a frontend's or a core's semaphore.
	VkSemaphore waits[1 + CORE_WAITS];
	VkPipelineStageFlags stages[1 + CORE_WAITS];
	uint32_t waitCount = 0;
	if (d->waitNext) {
		waits[waitCount] = d->waitNext;
		stages[waitCount++] = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
	}
	VkCommandBuffer list[2 + CORE_BUFFERS];
	uint32_t n = 0;
	if (d->core) {
		gvkCoreTake(d, last, waits, stages, &waitCount, list, &n);
	}
	if (d->early) {
		d->vk.EndCommandBuffer(d->early);
		list[n++] = d->early;
	}
	if (d->cb) {
		d->vk.EndCommandBuffer(d->cb);
		list[n++] = d->cb;
	}
	int const signals = last ? d->signalCount : 0;
	VkSubmitInfo const info = { VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, waitCount, waits, stages, n, list, (uint32_t) signals, d->signals };
	gvkLockQueue(d);
	VkResult const r = d->base.lost || gfxLoseNow(&d->base) ? VK_ERROR_DEVICE_LOST : d->vk.QueueSubmit(d->queue, 1, &info, last ? t->fence : VK_NULL_HANDLE);
	gvkUnlockQueue(d);
	d->waitNext = VK_NULL_HANDLE;
	if (last) {
		d->signalCount = 0;
	}
	if (r != VK_SUCCESS && !d->base.lost) {
		// The turn's earlier chunks went without a fence, and none comes after them now: what they use is
		// let go once the queue is idle, which a lost device's is at once. (Only this queue is ours to wait
		// for: a frontend's device may have others.)
		gvkLockQueue(d);
		d->vk.QueueWaitIdle(d->queue);
		gvkUnlockQueue(d);
		gvkLose(d, "the GPU took no more work", r);
	}
	d->cb = d->early = VK_NULL_HANDLE;
	++d->chunk;
	// The next chunk waits for everything submitted before it, which may include a core's work.
	d->barrierStages = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
	d->vertexOwed = true;
	d->chunkDraws = 0;
	if (!last) {
		return;
	}
	t->submitted = r == VK_SUCCESS;
	d->turn = (d->turn + 1) % TURNS;
	t = &d->turns[d->turn];
	turnWait(d, t);
	d->vk.ResetFences(d->device, 1, &t->fence);
	collect(d, t);
	d->vk.ResetCommandPool(d->device, t->pool, 0);
	t->buffersUsed = 0;
	for (int i = 0; i < t->poolCount; ++i) {
		d->vk.ResetDescriptorPool(d->device, t->pools[i], 0);
	}
	t->poolsUsed = 0;
	gvkStreamsRenew(d, t);
	t->serial = ++d->serial;
	gvkCacheMaybeSave(d);
}

void gvkWaitTurn(struct VkDev* d, uint64_t serial) {
	for (int i = 0; i < TURNS; ++i) {
		struct Turn* t = &d->turns[i];
		if (t->serial == serial) {
			turnWait(d, t);
		}
	}
}

void gvkFlush(GfxDevice* device) {
	submit(DEV(device), true);
}

void gvkFinish(GfxDevice* device) {
	struct VkDev* d = DEV(device);
	submit(d, true);
	for (int i = 0; i < TURNS; ++i) {
		turnWait(d, &d->turns[i]);
	}
}

// ---- Timers

GfxTimer* gvkCreateTimer(GfxDevice* device) {
	struct VkDev* d = DEV(device);
	if (!d->base.caps.timers) {
		return NULL;
	}
	struct VkTimer* t = calloc(1, sizeof *t);
	VkQueryPoolCreateInfo const info = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, NULL, 0, VK_QUERY_TYPE_TIMESTAMP, 2 * GFX_TIMES, 0 };
	if (!t || d->vk.CreateQueryPool(d->device, &info, NULL, &t->pool) != VK_SUCCESS) {
		free(t);
		gfxFail(device, "no timer");
		return NULL;
	}
	GVK_LINK(d->timers, t);
	return (GfxTimer*) t;
}

void gvkTimerFree(struct VkDev* d, struct VkTimer* t) {
	GVK_UNLINK(d->timers, t);
	d->vk.DestroyQueryPool(d->device, t->pool, NULL);
	free(t);
}

void gvkDestroyTimer(GfxDevice* device, GfxTimer* timer) {
	struct VkDev* d = DEV(device);
	struct VkTimer* t = (struct VkTimer*) timer;
	if (t) {
		// Turns still in flight may use its timestamps.
		GVK_UNLINK(d->timers, t);
		gvkGarbage(d, GARBAGE_QUERIES, NULL, (uint64_t) t->pool);
		free(t);
	}
}

// Both timestamps are written once everything before them is done (bottom of pipe), so one time ends
// where the next begins. A time's two queries are reset in the early command buffer, which runs before
// the chunk's.
void gvkTimerStart(GfxDevice* device, GfxTimer* timer) {
	struct VkDev* d = DEV(device);
	struct VkTimer* t = (struct VkTimer*) timer;
	if (!t || t->running) {
		return;
	}
	if (t->count == GFX_TIMES) {
		// Reuse the oldest time's queries. They're reset ahead of the chunk, so that can't happen if this
		// chunk writes them.
		if (t->chunk[t->first] == d->chunk) {
			return;
		}
		t->first = (t->first + 1) % GFX_TIMES;
		--t->count;
	}
	uint32_t const i = (uint32_t) ((t->first + t->count) % GFX_TIMES);
	d->vk.CmdResetQueryPool(early(d), t->pool, 2 * i, 2);
	d->vk.CmdWriteTimestamp(gvkMain(d), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, t->pool, 2 * i);
	t->running = true;
}

void gvkTimerStop(GfxDevice* device, GfxTimer* timer) {
	struct VkDev* d = DEV(device);
	struct VkTimer* t = (struct VkTimer*) timer;
	if (!t || !t->running) {
		return;
	}
	int const i = (t->first + t->count) % GFX_TIMES;
	d->vk.CmdWriteTimestamp(gvkMain(d), VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, t->pool, 2 * (uint32_t) i + 1);
	t->serial[i] = d->serial, t->chunk[i] = d->chunk;
	++t->count;
	t->running = false;
}

// Checks whether a turn's work is done, without waiting. The turn being recorded never is, and one
// whose slot a later turn has taken always is.
static bool turnDone(struct VkDev* d, uint64_t serial) {
	if (serial >= d->serial) {
		return false;
	}
	for (int i = 0; i < TURNS; ++i) {
		struct Turn* t = &d->turns[i];
		if (t->serial == serial) {
			VkResult const r = t->submitted ? d->vk.GetFenceStatus(d->device, t->fence) : VK_SUCCESS;
			if (r < 0) {
				gvkLose(d, "the GPU's work ended in an error", r);
			}
			return r == VK_SUCCESS;
		}
	}
	return true;
}

bool gvkTimerTake(GfxDevice* device, GfxTimer* timer, uint64_t* nanoseconds) {
	struct VkDev* d = DEV(device);
	struct VkTimer* t = (struct VkTimer*) timer;
	if (!t || !t->count || !turnDone(d, t->serial[t->first]) || d->base.lost) {
		return false;
	}
	uint64_t stamps[2];
	uint32_t const i = (uint32_t) t->first;
	VkResult const r = d->vk.GetQueryPoolResults(d->device, t->pool, 2 * i, 2, sizeof stamps, stamps, sizeof *stamps, VK_QUERY_RESULT_64_BIT);
	t->first = (t->first + 1) % GFX_TIMES;
	--t->count;
	if (r != VK_SUCCESS) {
		return false;
	}
	*nanoseconds = (uint64_t) ((double) ((stamps[1] - stamps[0]) & d->timestampMask) * (double) d->properties.limits.timestampPeriod);
	return true;
}

// ---- Transfers

// Checks whether a texture is a target of the open pass that hasn't begun yet and will start by clearing
// or discarding it. A copy that touches it has to come after that, as it did when the pass began at
// gfxBeginPass.
static bool beginsBefore(struct VkDev* d, const struct VkTex* t) {
	for (int i = 0; d->pass.open && !d->pass.begun && i < ATTACHMENTS; ++i) {
		struct GfxTarget const* target = i < GFX_TARGETS_MAX ? &d->pass.desc.colors[i] : &d->pass.desc.depth;
		if (d->pass.textures[i] == t && target->load != GFX_LOAD) {
			return true;
		}
	}
	return false;
}

// Returns the chunk's command buffer for a copy, with its textures in the layouts it needs. The pass is
// ended for it, and the copy waits for what came before.
VkCommandBuffer gvkTransferUsing(struct VkDev* d, const struct VkUse* uses, int n) {
	for (int i = 0; i < n; ++i) {
		if (beginsBefore(d, uses[i].t)) {
			activate(d, NULL, 0);
			break;
		}
	}
	suspend(d);
	VkCommandBuffer const cb = gvkMain(d);
	for (int i = 0; i < n; ++i) {
		uses[i].t->used = d->chunk;
	}
	gvkBarrier(d, cb, uses, n, d->barrierStages != 0, VK_PIPELINE_STAGE_TRANSFER_BIT);
	d->barrierStages |= VK_PIPELINE_STAGE_TRANSFER_BIT;
	// A copy with no textures is into a buffer, which may be read as vertices.
	if (!n || d->vertexReads) {
		d->vertexOwed = true;
	}
	return cb;
}

VkCommandBuffer gvkTransfer(struct VkDev* d) {
	return gvkTransferUsing(d, NULL, 0);
}

// Returns a command buffer for a copy into a texture. If the chunk's commands haven't used the texture,
// the copy goes ahead of them so the pass can carry on; otherwise it goes in order with them. Call
// gvkTransferDone after the copy.
VkCommandBuffer gvkTransferIntoTexture(struct VkDev* d, struct VkTex* t) {
	struct VkUse const use = { t, gvkLayoutFor(t, USE_INTO) };
	if (t->used == d->chunk || beginsBefore(d, t)) {
		return gvkTransferUsing(d, &use, 1);
	}
	bool const began = !d->early;
	VkCommandBuffer const cb = early(d);
	gvkBarrier(d, cb, &use, 1, !began && t->early == d->chunk, 0);
	t->early = d->chunk;
	return cb;
}

// A copy that runs ahead of the chunk's commands leaves its texture in the layout it's next used in, so
// a pass the chunk has going doesn't have to end for it.
void gvkTransferDone(struct VkDev* d, VkCommandBuffer cb, struct VkTex* t) {
	if (cb == d->early) {
		struct VkUse const use = { t, restingLayout(t) };
		gvkBarrier(d, cb, &use, 1, false, 0);
	}
}

// Returns a command buffer for a copy into the object that used and early belong to. If the chunk's
// commands haven't used it, the copy goes ahead of them so the pass can carry on; otherwise it goes in
// order with them.
VkCommandBuffer gvkTransferInto(struct VkDev* d, uint64_t* used, uint64_t* early_) {
	if (*used == d->chunk) {
		return gvkTransfer(d);
	}
	bool const began = !d->early;
	VkCommandBuffer const cb = early(d);
	if (!began && *early_ == d->chunk) {
		gvkFullBarrier(d, cb);
	}
	*early_ = d->chunk;
	return cb;
}

// ---- Passes

void gvkBeginPass(GfxDevice* device, const struct GfxPass* pass) {
	struct VkDev* d = DEV(device);
	if (d->pass.open) {
		gvkEndPass(device);
	}
	memset(&d->pass, 0, sizeof d->pass);
	d->pass.desc = *pass;
	int width = INT_MAX, height = INT_MAX, samples = 0;
	bool gap = false;
	for (int i = 0; i < ATTACHMENTS; ++i) {
		bool const color = i < GFX_TARGETS_MAX;
		struct GfxTarget const* target = color ? &pass->colors[i] : &pass->depth;
		struct VkTex* t = TEX(target->texture);
		if (!t) {
			gap |= color;
			continue;
		}
		if ((color && gap) || !(t->usage & GFX_TEXTURE_TARGET) || color == gfxFormatIsDepth(t->format) || (samples && t->samples != samples)) {
			gfxFail(device, "a pass's color targets are colors from 0 up, its depth a depth, all targets of one sample count");
			memset(&d->pass, 0, sizeof d->pass);
			return;
		}
		samples = t->samples;
		width = t->width < width ? t->width : width;
		height = t->height < height ? t->height : height;
		d->pass.textures[i] = t;
		d->pass.discards |= target->discard;
		if (color) {
			d->pass.layout.colors[i] = t->format;
		} else {
			d->pass.layout.depth = t->format;
		}
	}
	if (!samples) {
		gfxFail(device, "a pass with no targets");
		memset(&d->pass, 0, sizeof d->pass);
		return;
	}
	d->pass.layout.samples = samples;
	d->pass.width = width, d->pass.height = height;
	// Each resolve has to be a single-sample target with the same format as its multisampled color target
	// (not an integer format), and at least as big.
	for (int c = 0; c < GFX_TARGETS_MAX; ++c) {
		struct VkTex* r = TEX(pass->resolves[c]);
		struct VkTex const* t = d->pass.textures[c];
		if (!r) {
			continue;
		}
		bool const integer = t && gvkInteger(t->format);
		if (!t || t->samples < 2 || integer || r->samples != 1 || r->vkFormat != t->vkFormat || !(r->usage & GFX_TEXTURE_TARGET) ||
		    (r->usage & GFX_TEXTURE_TRANSIENT) || r->width < width || r->height < height) {
			gfxFail(device, "a resolve is a target of one sample, of its multisampled color target's format (not an integer one) and size");
			memset(&d->pass, 0, sizeof d->pass);
			return;
		}
		d->pass.resolves[c] = r;
	}
	// The area of the targets the pass covers.
	int x0 = 0, y0 = 0, x1 = width, y1 = height;
	if (pass->area[2] > 0 && pass->area[3] > 0) {
		x0 = pass->area[0] > 0 ? pass->area[0] : 0, y0 = pass->area[1] > 0 ? pass->area[1] : 0;
		x1 = pass->area[0] + pass->area[2] < width ? pass->area[0] + pass->area[2] : width;
		y1 = pass->area[1] + pass->area[3] < height ? pass->area[1] + pass->area[3] : height;
		if (x1 <= x0 || y1 <= y0) {
			gfxFail(device, "a pass's area outside its targets");
			memset(&d->pass, 0, sizeof d->pass);
			return;
		}
	}
	d->pass.area = (VkRect2D) { { x0, y0 }, { (uint32_t) (x1 - x0), (uint32_t) (y1 - y0) } };
	// If the pass's draws will read its targets, the pass begins with them in the layout they read them in.
	for (int c = 0; c < GFX_TARGETS_MAX && pass->fetch && d->dynamicRendering && samples == 1 && d->base.caps.framebufferFetch; ++c) {
		struct VkTex const* fetched = d->pass.textures[c];
		if (fetched && (fetched->usage & GFX_TEXTURE_FETCHED)) {
			d->pass.local |= 1u << c;
		}
	}
	d->pass.open = true;
	d->viewport = (VkViewport) { 0.0f, 0.0f, (float) width, (float) height, 0.0f, 1.0f };
	d->scissor = (VkRect2D) { { 0, 0 }, { (uint32_t) width, (uint32_t) height } };
	d->bound.viewport = d->bound.scissor = false;
	// The Vulkan render pass begins at the first draw or clear.
}

void gvkEndPass(GfxDevice* device) {
	struct VkDev* d = DEV(device);
	if (!d->pass.open) {
		return;
	}
	// A pass with no draws still does the clears it starts with.
	bool clears = false;
	for (int i = 0; !d->pass.begun && i < ATTACHMENTS; ++i) {
		struct GfxTarget const* target = i < GFX_TARGETS_MAX ? &d->pass.desc.colors[i] : &d->pass.desc.depth;
		clears |= d->pass.textures[i] && target->load == GFX_CLEAR;
	}
	if (clears) {
		activate(d, NULL, 0);
	}
	suspend(d);
	d->pass.open = false;
	// Targets that can be sampled move to their sampled layout at the next barrier, so a later pass that
	// samples them doesn't have to end for it.
	for (int i = 0; d->pass.begun && i < FRAMEBUFFER_VIEWS; ++i) {
		struct VkTex* t = i < ATTACHMENTS ? d->pass.textures[i] : d->pass.resolves[i - ATTACHMENTS];
		if (t && (t->usage & GFX_TEXTURE_SAMPLED) && d->pendingCount < PENDING_MAX) {
			gvkForgetPending(d, t);
			d->pending[d->pendingCount++] = t;
		}
	}
	// A tiler only starts drawing a pass once it has all of it.
	if (d->chunkDraws) {
		submit(d, false);
	}
}

// The setters below keep the command buffer's bound value when it doesn't change, because renderers set
// them for every batch.
void gvkViewport(GfxDevice* device, float x, float y, float width, float height) {
	struct VkDev* d = DEV(device);
	VkViewport const v = { x, y, width, height, 0.0f, 1.0f };
	if (memcmp(&v, &d->viewport, sizeof v)) {
		d->viewport = v;
		d->bound.viewport = false;
	}
}

void gvkScissor(GfxDevice* device, int x, int y, int width, int height) {
	struct VkDev* d = DEV(device);
	// Vulkan's scissor offset can't be negative.
	if (x < 0) {
		width += x, x = 0;
	}
	if (y < 0) {
		height += y, y = 0;
	}
	VkRect2D const r = { { x, y }, { (uint32_t) (width > 0 ? width : 0), (uint32_t) (height > 0 ? height : 0) } };
	if (memcmp(&r, &d->scissor, sizeof r)) {
		d->scissor = r;
		d->bound.scissor = false;
	}
}

void gvkBlendColor(GfxDevice* device, const float color[4]) {
	struct VkDev* d = DEV(device);
	if (memcmp(d->blendColor, color, sizeof d->blendColor)) {
		memcpy(d->blendColor, color, sizeof d->blendColor);
		d->bound.blendColor = false;
	}
}

void gvkStencilReference(GfxDevice* device, int reference) {
	struct VkDev* d = DEV(device);
	if (d->stencilReference != (uint32_t) reference) {
		d->stencilReference = (uint32_t) reference;
		d->bound.stencilReference = false;
	}
}

void gvkDepthBias(GfxDevice* device, float constant, float slope) {
	struct VkDev* d = DEV(device);
	if (d->depthBias[0] != constant || d->depthBias[1] != slope) {
		d->depthBias[0] = constant, d->depthBias[1] = slope;
		d->bound.depthBias = false;
	}
}

void gvkClearRect(GfxDevice* device, int target, int x, int y, int width, int height, const float value[4]) {
	struct VkDev* d = DEV(device);
	struct VkTex* t = d->pass.open && target >= GFX_CLEAR_STENCIL && target < GFX_TARGETS_MAX ? d->pass.textures[target < 0 ? GFX_TARGETS_MAX : target] : NULL;
	if (!t || (target == GFX_CLEAR_STENCIL && !(t->aspect & VK_IMAGE_ASPECT_STENCIL_BIT))) {
		gfxFail(device, "a clear of no target of the pass (or of no stencil)");
		return;
	}
	// Clip to the pass's area.
	VkRect2D const a = d->pass.area;
	int const ax1 = a.offset.x + (int) a.extent.width, ay1 = a.offset.y + (int) a.extent.height;
	int const x1 = x + width < ax1 ? x + width : ax1, y1 = y + height < ay1 ? y + height : ay1;
	x = x < a.offset.x ? a.offset.x : x, y = y < a.offset.y ? a.offset.y : y;
	if (x >= x1 || y >= y1 || (!d->pass.active && !activate(d, NULL, 0))) {
		return;
	}
	VkClearAttachment const attachment = { target == GFX_CLEAR_STENCIL ? VK_IMAGE_ASPECT_STENCIL_BIT : t->aspect, target < 0 ? 0 : (uint32_t) target,
		                                   clearOf(t, value) };
	VkClearRect const rect = { { { x, y }, { (uint32_t) (x1 - x), (uint32_t) (y1 - y) } }, 0, 1 };
	d->vk.CmdClearAttachments(d->cb, 1, &attachment, 1, &rect);
	d->pass.unordered |= target >= 0;
}

// ---- State for draws and dispatches

void gvkUse(GfxDevice* device, GfxProgram* program, const struct GfxState* state) {
	struct VkDev* d = DEV(device);
	static const struct GfxState none = { 0 };
	state = state ? state : &none;
	if (d->program != PROG(program) || memcmp(&d->state, state, sizeof *state)) {
		d->program = PROG(program);
		d->state = *state;
		++d->stateVersion;
		d->bound.dynamic = false;
	}
}

void gvkConstants(GfxDevice* device, const void* data, int size) {
	struct VkDev* d = DEV(device);
	size = size < 0 ? 0 : size > GFX_CONSTANTS_MAX ? GFX_CONSTANTS_MAX : size;
	if (memcmp(d->constants, data, (size_t) size)) {
		memcpy(d->constants, data, (size_t) size);
		++d->constantsVersion;
	}
}

void gvkBindBuffer(GfxDevice* device, int binding, GfxRef ref, size_t size) {
	struct VkDev* d = DEV(device);
	if (binding < 0 || binding >= GFX_BINDINGS_MAX) {
		gfxFail(device, "binding %d of none", binding);
		return;
	}
	struct Slot* s = &d->slots[binding];
	// A buffer or texture is unbound when it's destroyed (forget, in memory.c).
	if (s->type != GFX_BIND_STORAGE || s->buffer != BUF(ref.buffer) || s->offset != ref.offset || s->size != size || s->texture) {
		*s = (struct Slot) { GFX_BIND_STORAGE, BUF(ref.buffer), ref.offset, size, NULL, { 0 } };
		++d->slotsVersion;
	}
}

static void bindTexture(GfxDevice* device, int binding, GfxTexture* texture, struct GfxSampler sampler, enum GfxBindingType type) {
	struct VkDev* d = DEV(device);
	struct VkTex* t = TEX(texture);
	unsigned const needs = type == GFX_BIND_TEXTURE ? GFX_TEXTURE_SAMPLED : GFX_TEXTURE_STORAGE;
	if (binding < 0 || binding >= GFX_BINDINGS_MAX || (t && !(t->usage & needs))) {
		gfxFail(device, "a texture bound to binding %d it isn't for", binding);
		return;
	}
	struct Slot* s = &d->slots[binding];
	if (s->type != type || s->texture != t || s->buffer || s->sampler.filter != sampler.filter || s->sampler.wrapU != sampler.wrapU ||
	    s->sampler.wrapV != sampler.wrapV) {
		*s = (struct Slot) { type, NULL, 0, 0, t, sampler };
		++d->slotsVersion;
	}
}

void gvkBindTexture(GfxDevice* device, int binding, GfxTexture* texture, struct GfxSampler sampler) {
	bindTexture(device, binding, texture, sampler, GFX_BIND_TEXTURE);
}

void gvkBindStorageTexture(GfxDevice* device, int binding, GfxTexture* texture) {
	bindTexture(device, binding, texture, (struct GfxSampler) { 0 }, GFX_BIND_STORAGE_TEXTURE);
}

void gvkBindVertices(GfxDevice* device, GfxRef ref) {
	struct VkDev* d = DEV(device);
	d->vertices = ref;
	d->bound.vertices = false;
}

void gvkBindIndices(GfxDevice* device, GfxRef ref, bool wide) {
	struct VkDev* d = DEV(device);
	d->indices = ref, d->wide = wide;
	d->bound.indices = false;
}

// ---- Descriptor sets

// Allocates a set from the last of the pools that has room, adding a pool if none has.
static VkDescriptorSet fromPools(struct VkDev* d, VkDescriptorSetLayout layout, VkDescriptorPool** pools, int* poolCount, int* poolsUsed) {
	for (int tries = 0; tries < 2; ++tries) {
		if (*poolsUsed == *poolCount) {
			VkDescriptorPoolSize const sizes[] = { { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, SETS_PER_POOL * 4 },
				                                   { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, SETS_PER_POOL * 4 },
				                                   { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, SETS_PER_POOL * 8 },
				                                   { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, SETS_PER_POOL * 2 },
				                                   { VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, SETS_PER_POOL } };
			VkDescriptorPoolCreateInfo const info = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, SETS_PER_POOL,
				                                      (uint32_t) (sizeof sizes / sizeof *sizes), sizes };
			VkDescriptorPool* more = realloc(*pools, (size_t) (*poolCount + 1) * sizeof *more);
			if (!more) {
				return VK_NULL_HANDLE;
			}
			*pools = more;
			if (d->vk.CreateDescriptorPool(d->device, &info, NULL, &more[*poolCount]) != VK_SUCCESS) {
				return VK_NULL_HANDLE;
			}
			++*poolCount;
		}
		VkDescriptorSetAllocateInfo const info = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, (*pools)[*poolsUsed], 1, &layout };
		VkDescriptorSet set;
		if (d->vk.AllocateDescriptorSets(d->device, &info, &set) == VK_SUCCESS) {
			return set;
		}
		++*poolsUsed;
	}
	return VK_NULL_HANDLE;
}

// ---- Kept descriptor sets
//
// Without push descriptors, a set is made for each program and set of bindings the first time it's
// drawn or dispatched with, and kept from turn to turn, rather than made again from pools that are reset
// every turn (which Imagination's PerfDoc layer flags). Textures and buffers are known by their ids,
// which nothing later reuses, so a set isn't found again once something in it has gone. Bindings in a
// stream, whose places change from draw to draw, still take a set from the turn's pools. When the table
// is three quarters full, every kept set goes at once, their pools destroyed when the turn is done.

enum { KEPT_MAX = 512, KEPT_WORDS = 2 + GFX_BINDINGS_MAX * 4 };
struct KeptSet {
	uint64_t hash;
	uint32_t words;
	uint64_t* key;
	VkDescriptorSet set;
};

static uint64_t hashWords(const uint64_t* w, uint32_t n) {
	uint64_t h = 1469598103934665603ull;
	for (uint32_t i = 0; i < n; ++i) {
		h = (h ^ w[i]) * 1099511628211ull;
	}
	return h ? h : 1;
}

static void keptDrop(struct VkDev* d) {
	for (int i = 0; d->kept && i < KEPT_MAX; ++i) {
		free(d->kept[i].key);
		d->kept[i] = (struct KeptSet) { 0 };
	}
	d->keptCount = 0;
	for (int i = 0; i < d->keptPoolCount; ++i) {
		gvkGarbage(d, GARBAGE_DESCRIPTOR_POOL, NULL, (uint64_t) d->keptPools[i]);
	}
	d->keptPoolCount = d->keptPoolsUsed = 0;
}

// Returns the kept set for a key, making and writing it if there isn't one yet.
static VkDescriptorSet keptSet(struct VkDev* d, VkDescriptorSetLayout layout, const uint64_t* key, uint32_t words, VkWriteDescriptorSet* writes,
                               uint32_t n) {
	if (!d->kept && !(d->kept = calloc(KEPT_MAX, sizeof *d->kept))) {
		return VK_NULL_HANDLE;
	}
	uint64_t const hash = hashWords(key, words);
	uint32_t i = (uint32_t) hash & (KEPT_MAX - 1);
	for (; d->kept[i].hash; i = (i + 1) & (KEPT_MAX - 1)) {
		struct KeptSet const* k = &d->kept[i];
		if (k->hash == hash && k->words == words && !memcmp(k->key, key, words * sizeof *key)) {
			return k->set;
		}
	}
	if (d->keptCount >= KEPT_MAX * 3 / 4) {
		keptDrop(d);
		i = (uint32_t) hash & (KEPT_MAX - 1);
	}
	uint64_t* copy = malloc(words * sizeof *key);
	VkDescriptorSet const set = copy ? fromPools(d, layout, &d->keptPools, &d->keptPoolCount, &d->keptPoolsUsed) : VK_NULL_HANDLE;
	if (!set) {
		free(copy);
		return VK_NULL_HANDLE;
	}
	memcpy(copy, key, words * sizeof *key);
	for (uint32_t w = 0; w < n; ++w) {
		writes[w].dstSet = set;
	}
	d->vk.UpdateDescriptorSets(d->device, n, writes, 0, NULL);
	d->kept[i] = (struct KeptSet) { hash, words, copy, set };
	++d->keptCount;
	return set;
}

void gvkKeptFree(struct VkDev* d) {
	for (int i = 0; d->kept && i < KEPT_MAX; ++i) {
		free(d->kept[i].key);
	}
	free(d->kept);
	d->kept = NULL;
	d->keptCount = 0;
	for (int i = 0; i < d->keptPoolCount; ++i) {
		d->vk.DestroyDescriptorPool(d->device, d->keptPools[i], NULL);
	}
	free(d->keptPools);
	d->keptPools = NULL;
	d->keptPoolCount = d->keptPoolsUsed = 0;
}

static VkDescriptorSet allocate(struct VkDev* d, VkDescriptorSetLayout layout) {
	struct Turn* t = &d->turns[d->turn];
	return fromPools(d, layout, &t->pools, &t->poolCount, &t->poolsUsed);
}

// Binds each of the program's bindings to what's bound there, or to a stand-in of the right kind if
// nothing is.
static bool bindSet(struct VkDev* d, int point) {
	static const VkDescriptorType types[] = { [GFX_BIND_UNIFORM] = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, [GFX_BIND_STORAGE] = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
		                                      [GFX_BIND_TEXTURE] = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
		                                      [GFX_BIND_STORAGE_TEXTURE] = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
		                                      [GFX_BIND_TARGET] = VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT };
	struct VkProg* p = d->program;
	VkWriteDescriptorSet writes[GFX_BINDINGS_MAX];
	VkDescriptorBufferInfo buffers[GFX_BINDINGS_MAX];
	VkDescriptorImageInfo images[GFX_BINDINGS_MAX];
	uint32_t n = 0;
	// The GFX_BIND_TARGET bindings read color targets 0, 1 and on, in binding order.
	int target = 0;
	// Without push descriptors, the key of the kept set (keptSet): the program and bind point, then for
	// each binding its kind, what's bound there and how.
	uint64_t key[KEPT_WORDS];
	uint32_t words = 0;
	bool keep = !d->pushDescriptors;
	key[words++] = p->id;
	key[words++] = (uint64_t) point;
	for (int i = 0; i < GFX_BINDINGS_MAX; ++i) {
		enum GfxBindingType const type = p->bindings[i];
		if (type == GFX_BIND_NONE) {
			continue;
		}
		struct Slot const* s = &d->slots[i];
		writes[n] = (VkWriteDescriptorSet) { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, VK_NULL_HANDLE, (uint32_t) i, 0, 1, types[type], NULL, NULL, NULL };
		key[words++] = (uint64_t) i << 8 | (uint64_t) type;
		if (type == GFX_BIND_UNIFORM || type == GFX_BIND_STORAGE) {
			struct VkBuf* b = s->buffer ? s->buffer : d->dummyBuffer;
			VkDeviceSize const offset = s->buffer ? s->offset : 0;
			VkDeviceSize size = s->buffer && s->size ? s->size : b->size - offset;
			if (type == GFX_BIND_UNIFORM && size > d->properties.limits.maxUniformBufferRange) {
				size = d->properties.limits.maxUniformBufferRange;
			}
			buffers[n] = (VkDescriptorBufferInfo) { b->buffer, offset, size };
			writes[n].pBufferInfo = &buffers[n];
			b->used = d->chunk;
			b->id = b->id ? b->id : ++d->ids;
			keep &= !b->stream;
			key[words++] = b->id, key[words++] = offset, key[words++] = size;
		} else if (type == GFX_BIND_TARGET) {
			// The pass's color target, in the layout it's being drawn in.
			struct VkTex* t = target < GFX_TARGETS_MAX ? d->pass.textures[target] : NULL;
			++target;
			if (!t || !(t->usage & GFX_TEXTURE_FETCHED) || t->samples > 1) {
				gfxFail(&d->base, "%s reads a target that isn't fetched or has samples", p->name);
				return false;
			}
			images[n] = (VkDescriptorImageInfo) { VK_NULL_HANDLE, t->view, t->layout };
			writes[n].pImageInfo = &images[n];
			t->id = t->id ? t->id : ++d->ids;
			key[words++] = t->id, key[words++] = 0, key[words++] = (uint64_t) t->layout;
		} else {
			struct VkTex* t = s->type == type && s->texture ? s->texture : d->dummyTexture;
			images[n] = (VkDescriptorImageInfo) { type == GFX_BIND_TEXTURE ? gvkSampler(d, s->sampler) : VK_NULL_HANDLE, t->depthView ? t->depthView : t->view,
			                                      t->layout };
			writes[n].pImageInfo = &images[n];
			t->used = d->chunk;
			uint64_t sampler = 0;
			if (type == GFX_BIND_TEXTURE) {
				memcpy(&sampler, &s->sampler, sizeof s->sampler < sizeof sampler ? sizeof s->sampler : sizeof sampler);
			}
			t->id = t->id ? t->id : ++d->ids;
			key[words++] = t->id, key[words++] = sampler, key[words++] = (uint64_t) t->layout;
		}
		++n;
	}
	if (!n) {
		return true;
	}
	VkPipelineBindPoint const bindPoint = point ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS;
	if (d->pushDescriptors) {
		// Push only what changed since the last push for this layout, or everything for a new layout.
		bool const all = d->bound.pushedLayout[point] != p->layout;
		uint32_t m = 0;
		for (uint32_t i = 0; i < n; ++i) {
			struct Pushed now;
			memset(&now, 0, sizeof now);
			now.type = writes[i].descriptorType;
			if (writes[i].pBufferInfo) {
				now.buffer = writes[i].pBufferInfo->buffer, now.offset = writes[i].pBufferInfo->offset, now.range = writes[i].pBufferInfo->range;
			} else {
				now.sampler = writes[i].pImageInfo->sampler, now.view = writes[i].pImageInfo->imageView, now.layout = writes[i].pImageInfo->imageLayout;
			}
			struct Pushed* was = &d->bound.pushed[point][writes[i].dstBinding];
			if (all || memcmp(was, &now, sizeof now)) {
				*was = now;
				writes[m++] = writes[i];
			}
		}
		d->bound.pushedLayout[point] = p->layout;
		if (m) {
			d->vk.CmdPushDescriptorSetKHR(d->cb, bindPoint, p->layout, 0, m, writes);
		}
		return true;
	}
	VkDescriptorSet set = keep ? keptSet(d, p->setLayout, key, words, writes, n) : VK_NULL_HANDLE;
	if (!set) {
		set = allocate(d, p->setLayout);
		if (!set) {
			gfxFail(&d->base, "no descriptor set");
			return false;
		}
		for (uint32_t i = 0; i < n; ++i) {
			writes[i].dstSet = set;
		}
		d->vk.UpdateDescriptorSets(d->device, n, writes, 0, NULL);
	}
	d->vk.CmdBindDescriptorSets(d->cb, bindPoint, p->layout, 0, 1, &set, 0, NULL);
	return true;
}

// The parts of the dynamic state, as bits in bound.set.known (see setDynamic).
enum {
	DYNAMIC_CULL = 1, DYNAMIC_FRONT = 2, DYNAMIC_TOPOLOGY = 4, DYNAMIC_DEPTH_TEST = 8, DYNAMIC_DEPTH_WRITE = 16, DYNAMIC_DEPTH_COMPARE = 32,
	DYNAMIC_STENCIL_TEST = 64, DYNAMIC_STENCIL_OP = 128, DYNAMIC_DEPTH_BIAS = 256, DYNAMIC_BLEND = 512, DYNAMIC_EQUATION = 1024, DYNAMIC_MASK = 2048,
	DYNAMIC_STENCIL_READ = 4096, DYNAMIC_STENCIL_WRITE = 8192,
	// The parts a pipeline made for a pass without color targets leaves out of its dynamic state.
	DYNAMIC_COLORS = DYNAMIC_BLEND | DYNAMIC_EQUATION | DYNAMIC_MASK
};

// Binds the program's pipeline, bindings and constants for a draw (point 0) or a dispatch (1).
static bool ready(struct VkDev* d, int point) {
	struct VkProg* p = d->program;
	VkCommandBuffer const cb = d->cb;
	bool const changed = d->bound.program[point] != p;
	if (changed || d->bound.stateVersion[point] != d->stateVersion || !d->bound.pipeline[point]) {
		VkPipeline const pipeline = gvkPipeline(d, p, &d->state, point ? NULL : &d->pass.layout, point ? 0 : d->pass.local);
		if (!pipeline) {
			return false;
		}
		if (pipeline != d->bound.pipeline[point]) {
			d->vk.CmdBindPipeline(cb, point ? VK_PIPELINE_BIND_POINT_COMPUTE : VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
			// Pipelines for a pass without color targets have no blend state, dynamic or not, so the
			// blend state set earlier no longer holds on the command buffer.
			if (!point && d->pass.layout.colors[0] == GFX_FORMAT_NONE) {
				d->bound.set.known &= ~(uint32_t) DYNAMIC_COLORS;
			}
		}
		d->bound.pipeline[point] = pipeline, d->bound.stateVersion[point] = d->stateVersion;
	}
	if (changed || d->bound.slotsVersion[point] != d->slotsVersion) {
		if (!bindSet(d, point)) {
			return false;
		}
		d->bound.slotsVersion[point] = d->slotsVersion;
	}
	if (p->constantBytes && (changed || d->bound.constantsVersion[point] != d->constantsVersion)) {
		d->vk.CmdPushConstants(cb, p->layout, point ? VK_SHADER_STAGE_COMPUTE_BIT : VK_SHADER_STAGE_ALL_GRAPHICS, 0, (uint32_t) p->constantBytes,
		                       d->constants);
		d->bound.constantsVersion[point] = d->constantsVersion;
	}
	d->bound.program[point] = p;
	return true;
}

// Returns whether the command buffer's dynamic state for bit already holds value, and records that it
// does from now on.
static bool same(struct VkDev* d, uint32_t bit, uint32_t* was, uint32_t value) {
	if ((d->bound.set.known & bit) && *was == value) {
		return true;
	}
	d->bound.set.known |= bit, *was = value;
	return false;
}
static bool sameWords(struct VkDev* d, uint32_t bit, uint32_t* was, const uint32_t* value, size_t count) {
	if ((d->bound.set.known & bit) && !memcmp(was, value, count * sizeof *value)) {
		return true;
	}
	d->bound.set.known |= bit;
	memcpy(was, value, count * sizeof *value);
	return false;
}

// Sets the parts of the state the pipeline leaves to the command buffer: the stencil masks, and with
// dynamic state also the tests, cull, topology, depth bias and blend (for this pass's depth and colors).
// Only what differs from the command buffer's current values is set, so the driver re-emits less with
// each draw.
static void setDynamic(struct VkDev* d) {
	VkCommandBuffer const cb = d->cb;
	struct GfxState const* s = &d->state;
	bool const depth = d->pass.layout.depth != GFX_FORMAT_NONE && s->depthTest;
	bool const stencil = gfxFormatHasStencil(d->pass.layout.depth) && s->stencil;
	if (d->dynamicState) {
		if (!same(d, DYNAMIC_CULL, &d->bound.set.cull, (uint32_t) s->cull)) {
			d->vk.CmdSetCullMode(cb, s->cull);
		}
		VkFrontFace const front = s->clockwise ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
		if (!same(d, DYNAMIC_FRONT, &d->bound.set.front, (uint32_t) front)) {
			d->vk.CmdSetFrontFace(cb, front);
		}
		VkPrimitiveTopology const topology = gvkTopology(s->topology);
		if (!same(d, DYNAMIC_TOPOLOGY, &d->bound.set.topology, (uint32_t) topology)) {
			d->vk.CmdSetPrimitiveTopology(cb, topology);
		}
		if (!d->staticDepth) {
			if (!same(d, DYNAMIC_DEPTH_TEST, &d->bound.set.depthTest, depth)) {
				d->vk.CmdSetDepthTestEnable(cb, depth);
			}
			if (!same(d, DYNAMIC_DEPTH_WRITE, &d->bound.set.depthWrite, depth && s->depthWrite)) {
				d->vk.CmdSetDepthWriteEnable(cb, depth && s->depthWrite);
			}
			if (!same(d, DYNAMIC_DEPTH_COMPARE, &d->bound.set.depthCompare, (uint32_t) s->depthCompare)) {
				d->vk.CmdSetDepthCompareOp(cb, s->depthCompare);
			}
		}
		if (!same(d, DYNAMIC_STENCIL_TEST, &d->bound.set.stencilTest, stencil)) {
			d->vk.CmdSetStencilTestEnable(cb, stencil);
		}
		uint32_t const ops[4] = { s->stencilFail, s->stencilPass, s->stencilDepthFail, s->stencilCompare };
		if (!sameWords(d, DYNAMIC_STENCIL_OP, d->bound.set.stencilOp, ops, 4)) {
			d->vk.CmdSetStencilOp(cb, VK_STENCIL_FACE_FRONT_AND_BACK, s->stencilFail, s->stencilPass, s->stencilDepthFail, s->stencilCompare);
		}
		// Bind the vertex buffer again if the state's stride is different.
		if (d->bound.stride != (VkDeviceSize) s->stride) {
			d->bound.vertices = false;
		}
	}
	if (d->dynamicState2 && !same(d, DYNAMIC_DEPTH_BIAS, &d->bound.set.depthBias, s->depthBias)) {
		d->vk.CmdSetDepthBiasEnable(cb, s->depthBias);
	}
	if (d->dynamicBlend) {
		uint32_t n = 0;
		while (n < GFX_TARGETS_MAX && d->pass.layout.colors[n] != GFX_FORMAT_NONE) {
			++n;
		}
		// Blend state is the same for every target, except that integer targets don't blend and the targets
		// the draw leaves alone get no channels. What's recorded holds for as many targets as the pass has.
		if (n && d->bound.set.colors != n) {
			d->bound.set.known &= ~(uint32_t) DYNAMIC_COLORS;
			d->bound.set.colors = n;
		}
		uint32_t const equation[6] = { s->colorSrc, s->colorDst, s->colorOp, s->alphaSrc, s->alphaDst, s->alphaOp };
		VkBool32 enables[GFX_TARGETS_MAX];
		VkColorBlendEquationEXT equations[GFX_TARGETS_MAX];
		VkColorComponentFlags masks[GFX_TARGETS_MAX];
		uint32_t blends = 0, writes = 0;
		for (uint32_t i = 0; i < n; ++i) {
			enables[i] = s->blend && !gvkInteger(d->pass.layout.colors[i]);
			equations[i] = (VkColorBlendEquationEXT) { s->colorSrc, s->colorDst, s->colorOp, s->alphaSrc, s->alphaDst, s->alphaOp };
			masks[i] = (s->noTargets >> i) & 1 ? 0 : 15u & ~(unsigned) s->noWrite;
			blends |= enables[i] << i, writes |= masks[i] << 4 * i;
		}
		if (n && !same(d, DYNAMIC_BLEND, &d->bound.set.blend, blends)) {
			d->vk.CmdSetColorBlendEnableEXT(cb, 0, n, enables);
		}
		if (n && !sameWords(d, DYNAMIC_EQUATION, d->bound.set.equation, equation, 6)) {
			d->vk.CmdSetColorBlendEquationEXT(cb, 0, n, equations);
		}
		if (n && !same(d, DYNAMIC_MASK, &d->bound.set.mask, writes)) {
			d->vk.CmdSetColorWriteMaskEXT(cb, 0, n, masks);
		}
	}
	if (!same(d, DYNAMIC_STENCIL_READ, &d->bound.set.stencilRead, s->stencilRead)) {
		d->vk.CmdSetStencilCompareMask(cb, VK_STENCIL_FACE_FRONT_AND_BACK, s->stencilRead);
	}
	if (!same(d, DYNAMIC_STENCIL_WRITE, &d->bound.set.stencilWrite, s->stencilWrite)) {
		d->vk.CmdSetStencilWriteMask(cb, VK_STENCIL_FACE_FRONT_AND_BACK, s->stencilWrite);
	}
	d->bound.dynamic = true;
}

// Lists the textures the program reads or writes (a stand-in where nothing is bound) with the layouts it
// uses them in. For a draw, a texture that's also a target of the pass goes in the general layout, and
// so does that target. A draw that reads targets where it draws marks them in pass.local, which puts
// them in the local read layout.
static int bindingUses(struct VkDev* d, struct VkUse* uses, bool draw) {
	struct VkProg* p = d->program;
	int n = 0;
	// Only targets made to be read can be put in that layout. bindSet fails a program reading another.
	for (int c = 0; draw && c < GFX_TARGETS_MAX; ++c) {
		struct VkTex const* t = d->pass.textures[c];
		if (((p->fetches >> c) & 1) && t && (t->usage & GFX_TEXTURE_FETCHED) && t->samples == 1) {
			d->pass.local |= 1u << c;
		}
	}
	for (int i = 0; i < GFX_BINDINGS_MAX; ++i) {
		enum GfxBindingType const type = p->bindings[i];
		if (type != GFX_BIND_TEXTURE && type != GFX_BIND_STORAGE_TEXTURE) {
			continue;
		}
		struct Slot const* s = &d->slots[i];
		struct VkTex* t = s->type == type && s->texture ? s->texture : d->dummyTexture;
		int use = type == GFX_BIND_TEXTURE ? USE_SAMPLED : USE_STORAGE;
		for (int k = 0; draw && k < ATTACHMENTS; ++k) {
			if (d->pass.textures[k] == t) {
				use = USE_GENERAL;
				d->pass.general |= 1u << k;
			}
		}
		uses[n++] = (struct VkUse) { t, gvkLayoutFor(t, use) };
	}
	return n;
}

static bool drawReady(struct VkDev* d) {
	if (!d->pass.open) {
		gfxFail(&d->base, "a draw outside a pass");
		return false;
	}
	if (!d->program || d->program->compute) {
		gfxFail(&d->base, "a draw with no vertex and fragment program");
		return false;
	}
	d->passStores |= d->program->stores;
	// A program that reads more than its vertices in its vertex stage can draw in a pass whose barrier left
	// the vertex stages out, when it's the first such program and was made while the pass was going. The
	// pass ends, and resumes behind a barrier that holds them back too.
	if (d->program->vertexReads && d->vertexOwed && d->pass.active) {
		suspend(d);
	}
	// What the draw samples changes layout outside the pass: before the pass begins or resumes, or, for a
	// texture first sampled after the pass has begun and in another layout, by ending the pass for a
	// moment.
	struct VkUse uses[GFX_BINDINGS_MAX];
	int n = 0;
	if (!d->pass.active || d->bound.program[0] != d->program || d->bound.slotsVersion[0] != d->slotsVersion) {
		unsigned const general = d->pass.general, local = d->pass.local;
		n = bindingUses(d, uses, true);
		bool changes = d->pass.general != general || d->pass.local != local;
		for (int i = 0; i < n && !changes; ++i) {
			changes = !uses[i].t->fixed && uses[i].t->layout != uses[i].layout;
		}
		if (changes) {
			suspend(d);
		}
	}
	if ((!d->pass.active && !activate(d, uses, n)) || !ready(d, 0)) {
		return false;
	}
	VkCommandBuffer const cb = d->cb;
	// A draw that reads its target in rasterization order waits behind a barrier for what was written
	// without it (orderBarrier). The second in a pass can also need a wait of its own (secondDrawWaits).
	if (d->orderBarrier && d->pass.local) {
		if (d->program->fetches && !d->state.noFetch) {
			bool const waits = d->secondDrawWaits && d->pass.fetched == 1;
			d->pass.fetched += d->pass.fetched < 2;
			if (d->pass.unordered || waits) {
				VkMemoryBarrier const m = { VK_STRUCTURE_TYPE_MEMORY_BARRIER, NULL, d->pass.unordered ? VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT : 0,
				                            d->pass.unordered ? VK_ACCESS_INPUT_ATTACHMENT_READ_BIT : 0 };
				d->vk.CmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_DEPENDENCY_BY_REGION_BIT, 1, &m,
				                         0, NULL, 0, NULL);
				d->pass.unordered = false;
			}
		} else {
			d->pass.unordered = true;
		}
	}
	if (!d->bound.viewport) {
		d->vk.CmdSetViewport(cb, 0, 1, &d->viewport);
		d->bound.viewport = true;
	}
	if (!d->bound.scissor) {
		// Clip to the pass's area, since Vulkan doesn't keep anything drawn outside it.
		VkRect2D const a = d->pass.area, s = d->scissor;
		int32_t const x0 = s.offset.x > a.offset.x ? s.offset.x : a.offset.x, y0 = s.offset.y > a.offset.y ? s.offset.y : a.offset.y;
		int64_t const sx1 = (int64_t) s.offset.x + s.extent.width, sy1 = (int64_t) s.offset.y + s.extent.height;
		int64_t const ax1 = (int64_t) a.offset.x + a.extent.width, ay1 = (int64_t) a.offset.y + a.extent.height;
		int64_t const x1 = sx1 < ax1 ? sx1 : ax1, y1 = sy1 < ay1 ? sy1 : ay1;
		VkRect2D const inside = { { x0, y0 }, { (uint32_t) (x1 > x0 ? x1 - x0 : 0), (uint32_t) (y1 > y0 ? y1 - y0 : 0) } };
		d->vk.CmdSetScissor(cb, 0, 1, &inside);
		d->bound.scissor = true;
	}
	if (!d->bound.blendColor) {
		d->vk.CmdSetBlendConstants(cb, d->blendColor);
		d->bound.blendColor = true;
	}
	if (!d->bound.stencilReference) {
		d->vk.CmdSetStencilReference(cb, VK_STENCIL_FACE_FRONT_AND_BACK, d->stencilReference);
		d->bound.stencilReference = true;
	}
	if (!d->bound.depthBias) {
		d->vk.CmdSetDepthBias(cb, d->depthBias[0], 0.0f, d->depthBias[1]);
		d->bound.depthBias = true;
	}
	if (!d->bound.dynamic) {
		setDynamic(d);
	}
	// Bind the vertex buffer only for a program that reads one. A pipeline for a program that doesn't has
	// no vertex binding, so with dynamic state there's no stride to set, and binding a buffer would drop
	// the stride set before.
	bool reads = false;
	for (int i = 0; i < GFX_ATTRIBUTES_MAX; ++i) {
		reads |= d->state.attributes[i].format > GFX_ATTRIBUTE_NONE && d->state.attributes[i].format <= GFX_UINT4;
	}
	if (!reads) {
		d->bound.vertices = false;
	} else if (!d->bound.vertices && d->vertices.buffer) {
		struct VkBuf* b = BUF(d->vertices.buffer);
		VkDeviceSize const offset = d->vertices.offset, stride = d->state.stride;
		if (d->dynamicState) {
			d->vk.CmdBindVertexBuffers2(cb, 0, 1, &b->buffer, &offset, NULL, &stride);
			d->bound.stride = stride;
		} else {
			d->vk.CmdBindVertexBuffers(cb, 0, 1, &b->buffer, &offset);
		}
		b->used = d->chunk;
		d->bound.vertices = true;
	}
	return true;
}

void gvkDraw(GfxDevice* device, int vertices, int first) {
	struct VkDev* d = DEV(device);
	if (vertices > 0 && drawReady(d)) {
		d->vk.CmdDraw(d->cb, (uint32_t) vertices, 1, (uint32_t) first, 0);
		++d->chunkDraws;
	}
}

void gvkDrawIndexed(GfxDevice* device, int indices, int first, int vertexOffset) {
	struct VkDev* d = DEV(device);
	if (!d->indices.buffer) {
		gfxFail(device, "an indexed draw with no indices bound");
		return;
	}
	if (indices <= 0 || !drawReady(d)) {
		return;
	}
	if (!d->bound.indices) {
		struct VkBuf* b = BUF(d->indices.buffer);
		d->vk.CmdBindIndexBuffer(d->cb, b->buffer, d->indices.offset, d->wide ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16);
		b->used = d->chunk;
		d->bound.indices = true;
	}
	d->vk.CmdDrawIndexed(d->cb, (uint32_t) indices, 1, (uint32_t) first, vertexOffset, 0);
	++d->chunkDraws;
}

void gvkDispatch(GfxDevice* device, int x, int y, int z) {
	struct VkDev* d = DEV(device);
	if (!d->program || !d->program->compute) {
		gfxFail(device, "a dispatch with no compute program");
		return;
	}
	suspend(d);
	VkCommandBuffer const cb = gvkMain(d);
	struct VkUse uses[GFX_BINDINGS_MAX];
	int const n = bindingUses(d, uses, false);
	for (int i = 0; i < n; ++i) {
		uses[i].t->used = d->chunk;
	}
	gvkBarrier(d, cb, uses, n, d->barrierStages != 0, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
	if (!ready(d, 1)) {
		barrierUnused(d);
		return;
	}
	d->vk.CmdDispatch(cb, (uint32_t) x, (uint32_t) y, (uint32_t) z);
	// What it stores may be read as vertices.
	d->barrierStages |= VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
	d->vertexOwed = true;
}
