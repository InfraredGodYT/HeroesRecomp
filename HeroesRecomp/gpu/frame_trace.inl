// Frame trace (Heroes debugging tool): press F9 in game and the next frame is recorded into
// frame_trace_<n>/ next to the exe:
//   trace.txt   one line per render-target change, clear, texture update and draw call, with the render target,
//               viewport, shaders, blend/depth state and the textures bound to stages 0-3 (T<id>);
//               every texture is described once when first seen ("T<id> = ...").
//   T<id>.dds   mip 0 of each of those textures as the GPU holds it at the end of the frame (read back from the GPU).
//               The frame itself is the texture marked BACKBUFFER. Unsupported formats are skipped (noted in trace.txt).
// The goal is to replace guessing with evidence: a broken screen can be traced to the draw and the texture that
// produce it.
//
// Included by video.cpp (it uses the renderer's file-local state), so this is not a separate translation unit.
// Runs on the render thread only, so no locking.
//
// C++ notes: `namespace FrameTrace { ... }` groups these names like a Lua module table; `static` here means
// "private to this file". std::unordered_map is a hash map (a Lua table keyed by pointer).

namespace SamplingProfiler { void Toggle(); } // heroes/sampling_profiler.cpp

namespace FrameTrace
{
	static bool s_keyWasDown = false;
	static bool s_pending = false; // F9 seen: start with the next frame
	static bool s_active = false;  // recording the current frame
	static int s_captureCount = 0;
	static FILE* s_log = nullptr;
	static uint32_t s_drawIndex = 0;
	static std::filesystem::path s_dir;
	static std::vector<GuestBaseTexture*> s_textures;
	static float s_vsPrev[X_D3DVS_CONSTREG_COUNT][4]; // last dumped vertex shader constants (reset per trace)
	static std::set<uint64_t> s_vsHashes;
	static int s_stepCount = 0;                          // per-draw captures taken in this trace
	static const void* s_lastDecl = nullptr;            // last vertex declaration printed (reset per trace)
	static uint32_t s_vsHandle = 0;                      // last SetVertexShader handle (for the Xbox vertex layout)
	static GuestBuffer* s_stream0 = nullptr;             // last vertex buffer bound to stream 0 (to print small DIP draws)
	static uint32_t s_stream0Stride = 0;
	static VertexShaderMode s_vsMode = VertexShaderMode::FixedFunction;              // programmable vertex shaders used in the traced frame
	static std::unordered_map<GuestBaseTexture*, int> s_ids;

	struct Readback
	{
		int id;
		std::string name; // file name inside the trace folder; empty = T<id>.dds
		std::unique_ptr<RenderBuffer> buffer;
		RenderFormat format;
		uint32_t width, height, rowPitch, rows, tightRowBytes;
	};
	static std::vector<Readback> s_readbacks;

	static const char* ResourceTypeName(ResourceType type)
	{
		switch (type)
		{
		case ResourceType::Texture: return "tex";
		case ResourceType::VolumeTexture: return "vol";
		case ResourceType::RenderTarget: return "rt";
		case ResourceType::DepthStencil: return "depth";
		default: return "?";
		}
	}

	// Pointers here come from guest memory. A guest NULL translated to a host pointer is the guest memory base (+ a
	// small offset), not nullptr: the first version of this trace read through such a pointer and crashed
	// (2026-12-01, during the intro movie). Treat the first 64 KB of guest memory as "no object".
	static bool Valid(const void* p)
	{
		const auto addr = (const uint8_t*)p;
		return p != nullptr && !(addr >= g_memory.base && addr < g_memory.base + 0x10000);
	}

	// True if [p, p+size) is committed, readable memory (asks Windows; never touches the memory). Used before reading a
	// vertex buffer's CPU copy: the buffer remembered for stream 0 can be freed or hold a bad pointer by the time a draw
	// is traced (2026-12-05: reading one crashed the game on F9).
	static bool Readable(const void* p, size_t size)
	{
		if (!Valid(p))
			return false;
		uintptr_t at = reinterpret_cast<uintptr_t>(p);
		while (size > 0)
		{
			MEMORY_BASIC_INFORMATION mbi{};
			if (VirtualQuery(reinterpret_cast<LPCVOID>(at), &mbi, sizeof(mbi)) == 0 || mbi.State != MEM_COMMIT ||
				(mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)))
				return false;
			const uintptr_t end = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
			if (end - at >= size)
				return true;
			size -= end - at;
			at = end;
		}
		return true;
	}

	// Returns the texture's id, describing it in the log the first time it is seen.
	static int Id(GuestBaseTexture* t)
	{
		if (!Valid(t))
			return -1;
		auto it = s_ids.find(t);
		if (it != s_ids.end())
			return it->second;

		const int id = (int)s_textures.size();
		s_ids[t] = id;
		s_textures.push_back(t);

		fprintf(s_log, "T%d = %s guest 0x%08X Format 0x%08X Data 0x%08X g %ux%u host %ux%u hostfmt %d", id,
			ResourceTypeName(t->type), g_memory.MapVirtual(t), t->guestResource.Format, t->guestResource.Data,
			t->g_width, t->g_height, t->width, t->height, (int)t->format);
		if (t->type == ResourceType::Texture || t->type == ResourceType::VolumeTexture)
		{
			auto* tex = static_cast<GuestTexture*>(t);
			// Also save the game's own copy of mip 0 from guest memory (T<id>.guest, raw Xbox layout: swizzled or
			// DXT blocks), to tell a wrong upload (guest copy fine, GPU copy wrong) from wrong data in memory.
			const uint32_t format = (t->guestResource.Format >> 8) & 0xFF;
			const uint32_t data = t->guestResource.Data;
			uint32_t bytes = 0;
			if (format == 0x0C) // DXT1
				bytes = std::max(1u, t->g_width / 4) * std::max(1u, t->g_height / 4) * 8;
			else if (format == 0x0E || format == 0x0F) // DXT3/DXT5 (DXT2/4 share codes)
				bytes = std::max(1u, t->g_width / 4) * std::max(1u, t->g_height / 4) * 16;
			else
				bytes = t->g_width * t->g_height * ((XBFormatBitsPerPixel((X_D3DFORMAT)format) + 7) / 8);
			if (data != 0 && bytes != 0 && bytes <= 16u * 1024 * 1024)
			{
				// Physical memory is mirrored at 0x80000000 on the Xbox; Data holds a physical offset.
				const uint8_t* src = g_memory.base + (data | 0x80000000u);
				if (FILE* f = fopen((s_dir / fmt::format("T{}.guest", id)).string().c_str(), "wb"))
				{
					fwrite(src, 1, bytes, f);
					fclose(f);
				}
			}
			fprintf(s_log, " rt=%d fmv=%d mapped=%d live %ux%u", tex->isRenderTarget, tex->isFmv,
				tex->mappedMemory != nullptr, tex->liveWidth, tex->liveHeight);
		}
		else if (t == g_backBuffer)
		{
			fprintf(s_log, " BACKBUFFER");
		}
		fprintf(s_log, "\n");
		return id;
	}

	// Called once per frame at its end (render thread). Starts a trace one frame after F9 goes down.
	static void PollKey()
	{
		const bool down = SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_F9] != 0;
		if (down && !s_keyWasDown && !s_active)
			s_pending = true;
		s_keyWasDown = down;

		// Heroes: F10 starts/stops the sampling profiler (heroes/sampling_profiler.cpp).
		static bool s_f10WasDown = false;
		const bool f10 = SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_F10] != 0;
		if (f10 && !s_f10WasDown)
			SamplingProfiler::Toggle();
		s_f10WasDown = f10;
		// For unattended tests: HEROES_PROFILE_FRAMES=<start frame>,<stop frame>
		static long s_profStart = -1, s_profStop = -1, s_profFrame = 0;
		static const bool s_profParsed = [] {
			if (const char* v = getenv("HEROES_PROFILE_FRAMES"))
				sscanf(v, "%ld,%ld", &s_profStart, &s_profStop);
			return true;
		}();
		(void)s_profParsed;
		++s_profFrame;
		if (s_profFrame == s_profStart || s_profFrame == s_profStop)
			SamplingProfiler::Toggle();

		// For unattended tests: HEROES_FRAMETRACE_AT=<frame number> records that frame without a key press.
		static const long s_traceAt = [] { const char* v = getenv("HEROES_FRAMETRACE_AT"); return v ? atol(v) : -1L; }();
		static long s_frame = 0;
		if (++s_frame == s_traceAt && !s_active)
			s_pending = true;
	}

	static void BeginIfPending()
	{
		if (!s_pending)
			return;
		s_pending = false;

		s_dir = fmt::format("frame_trace_{}", s_captureCount++);
		std::error_code ec;
		std::filesystem::create_directories(s_dir, ec);
		s_log = fopen((s_dir / "trace.txt").string().c_str(), "w");
		if (s_log == nullptr)
			return;
		s_active = true;
		s_drawIndex = 0;
		s_textures.clear();
		s_ids.clear();
		memset(s_vsPrev, 0, sizeof(s_vsPrev));
		s_vsHashes.clear();
		s_stepCount = 0;
		s_lastDecl = nullptr;
		LOGFN("[frametrace] recording one frame into {}", s_dir.string());
	}

	static const char* DrawName(RenderCommandType type)
	{
		switch (type)
		{
		case RenderCommandType::DrawPrimitive: return "DP";
		case RenderCommandType::DrawIndexedPrimitive: return "DIP";
		case RenderCommandType::DrawPrimitiveUP: return "DPUP";
		default: return "?";
		}
	}

	// Called for every render command while a frame is being recorded, before the command runs.
	static void OnCommand(const RenderCommand& cmd)
	{
		// Stream 0's vertex buffer is tracked all the time (a HUD buffer is often bound in an earlier frame), and
		// forgotten when it is destroyed.
		if (cmd.type == RenderCommandType::SetStreamSource && cmd.setStreamSource.StreamNumber == 0)
		{
			s_stream0 = cmd.setStreamSource.vertexBuffer;
			s_stream0Stride = cmd.setStreamSource.stride;
		}
		else if (cmd.type == RenderCommandType::DestructResource && cmd.destructResource.resource == s_stream0)
		{
			s_stream0 = nullptr;
		}
		if (!s_active)
			return;

		switch (cmd.type)
		{
		case RenderCommandType::DestructResource:
		{
			// Forget textures destroyed during the frame, so the readback never touches freed memory.
			auto it = s_ids.find(static_cast<GuestBaseTexture*>(cmd.destructResource.resource));
			if (it != s_ids.end())
			{
				fprintf(s_log, "Destroy T%d\n", it->second);
				s_textures[it->second] = nullptr;
				s_ids.erase(it);
			}
			break;
		}
		case RenderCommandType::SetVertexShader:
			s_vsHandle = cmd.setVertexShader.handle;
			s_vsMode = cmd.setVertexShader.type;
			break;
		case RenderCommandType::SetRenderTarget:
			fprintf(s_log, "SetRenderTarget T%d\n", Id(cmd.setRenderTarget.renderTarget));
			break;
		case RenderCommandType::SetDepthStencilSurface:
			fprintf(s_log, "SetDepthStencil T%d\n", Id(cmd.setDepthStencilSurface.depthStencil));
			break;
		case RenderCommandType::Clear:
			fprintf(s_log, "Clear flags 0x%X color %.2f %.2f %.2f %.2f z %.3f fixed %d (RT T%d)\n", cmd.clear.flags,
				cmd.clear.color[0], cmd.clear.color[1], cmd.clear.color[2], cmd.clear.color[3], cmd.clear.z,
				cmd.clear.isFixed, Id(g_renderTarget));
			break;
		case RenderCommandType::SetViewport:
			fprintf(s_log, "SetViewport %.1f,%.1f %.1fx%.1f z %.2f-%.2f fixed %d\n", cmd.setViewport.x, cmd.setViewport.y,
				cmd.setViewport.width, cmd.setViewport.height, cmd.setViewport.minDepth, cmd.setViewport.maxDepth,
				cmd.setViewport.isFixed);
			break;
		case RenderCommandType::UnlockTextureRect:
			fprintf(s_log, "UnlockTextureRect T%d\n", Id(cmd.unlockTextureRect.texture));
			break;
		case RenderCommandType::DrawPrimitive:
		case RenderCommandType::DrawIndexedPrimitive:
		case RenderCommandType::DrawPrimitiveUP:
		{
			uint32_t prim = 0, count = 0;
			bool isFixed = false;
			if (cmd.type == RenderCommandType::DrawPrimitive)
			{
				prim = cmd.drawPrimitive.primitiveType; count = cmd.drawPrimitive.primitiveCount; isFixed = cmd.drawPrimitive.isFixed;
			}
			else if (cmd.type == RenderCommandType::DrawIndexedPrimitive)
			{
				prim = cmd.drawIndexedPrimitive.primitiveType; count = cmd.drawIndexedPrimitive.primCount; isFixed = cmd.drawIndexedPrimitive.isFixed;
			}
			else
			{
				prim = cmd.drawPrimitiveUP.primitiveType; count = cmd.drawPrimitiveUP.primitiveCount; isFixed = cmd.drawPrimitiveUP.isFixed;
			}

			// Look the textures up first, so their "T<id> = ..." lines come before this draw's line.
			const int rtId = Id(g_renderTarget);
			const int dsId = Id(g_depthStencil); // -1 = no depth buffer bound
			int stageIds[4];
			for (int stage = 0; stage < 4; stage++)
				stageIds[stage] = Valid(g_textures[stage]) ? Id(g_textures[stage]) : -1;

			const auto& ps = g_pipelineState;
			const auto& vp = g_renderviewport.vp;
			fprintf(s_log, "D%04u %s prim %u count %u fixed %d | RT T%d vp %.0f,%.0f %.0fx%.0f | VS type %d %016llX PS %s %016llX"
				" | blend %d %d->%d z %d/%d func %d ds T%d zscale %.4g vpz %.2f-%.2f cull %d spec 0x%X | tex",
				s_drawIndex++, DrawName(cmd.type), prim, count, isFixed, rtId, vp.x, vp.y, vp.width, vp.height,
				(int)ps.vertexShaderType, Valid(ps.vertexShader) ? (unsigned long long)ps.vertexShader->runtimeHash : 0ull,
				ps.isFixedFunctionPS ? "fixed" : "prog", Valid(ps.pixelShader) ? (unsigned long long)ps.pixelShader->runtimeHash : 0ull,
				ps.alphaBlendEnable, (int)ps.srcBlend, (int)ps.destBlend, ps.zEnable, ps.zWriteEnable, (int)ps.zFunc, dsId,
				g_ZScale, vp.minDepth, vp.maxDepth, (int)ps.cullMode, ps.specConstants);
			for (int stage = 0; stage < 4; stage++)
			{
				if (stageIds[stage] >= 0)
					fprintf(s_log, " %d:T%d", stage, stageIds[stage]);
			}
			// Stage 0 sampler as the host uses it: filter (min/mag/mip, plume RenderFilter: 0 nearest, 1 linear) and
			// address mode (plume RenderTextureAddressMode: 1 wrap, 2 mirror, 3 clamp, 4 border).
			{
				const auto& sd = g_samplerDescs[0];
				fprintf(s_log, " smp0 f%d/%d/%d a%d/%d", (int)sd.minFilter, (int)sd.magFilter, (int)sd.mipmapMode,
					(int)sd.addressU, (int)sd.addressV);
			}
			// Texture stage combiner (D3DTSS values as the game set them): color op(arg1,arg2) / alpha op(arg1,arg2),
			// texcoord index (high bits = texcoord generation, e.g. 0x30000 camera-space reflection for env maps).
			const auto& sc = g_sharedConstants;
			// Format: s<stage> c<op>(arg1,arg2[,arg0]) a<op>(...) [->result] tci <index>; stages after the first
			// disabled one (op 1) are not shown. Xbox D3DTOP: 1 disable, 2 selectarg1, 3 selectarg2, 4 modulate,
			// 7 add, 23 multiplyadd, 24 lerp; D3DTA: 0 diffuse, 1 current, 2 texture, 3 tfactor, 4 specular, 5 temp.
			for (int stage = 0; stage < 4; stage++)
			{
				fprintf(s_log, " | s%d c%u(%u,%u", stage, sc.color_op[stage], sc.color_arg1[stage], sc.color_arg2[stage]);
				if (sc.color_op[stage] == 23 || sc.color_op[stage] == 24)
					fprintf(s_log, ",%u", sc.color_arg0[stage]);
				fprintf(s_log, ") a%u(%u,%u", sc.alpha_op[stage], sc.alpha_arg1[stage], sc.alpha_arg2[stage]);
				if (sc.alpha_op[stage] == 23 || sc.alpha_op[stage] == 24)
					fprintf(s_log, ",%u", sc.alpha_arg0[stage]);
				fprintf(s_log, ")");
				if (sc.result_arg[stage] != 1) // 1 = current (default)
					fprintf(s_log, "->%u", sc.result_arg[stage]);
				fprintf(s_log, " tci 0x%X", sc.TEXCOORDINDEX[stage]);
				if (sc.color_op[stage] == 1)
					break;
			}
			fprintf(s_log, " | tfactor %.3f %.3f %.3f %.3f", sc.TextureFactor[0], sc.TextureFactor[1], sc.TextureFactor[2],
				sc.TextureFactor[3]);
			// Non-fixed-function draws (passthrough / programmable) read these from the programmable constant bank:
			// which vertex registers use a default value instead of vertex data (v0 position, v3 diffuse, v9 texcoord
			// 0...), and the screen-space scale/offset that reverseScreenspaceTransform undoes.
			if (!isFixed)
			{
				const float* c = reinterpret_cast<const float*>(g_vertexShaderConstants);
				fprintf(s_log, " | vdef");
				for (int i = 0; i < 16; i++)
					fprintf(s_log, "%d", c[HOST_D3DVS_CONSTREG_VREGDEFAULTS_FLAG_BASE * 4 + i] != 0.0f ? 1 : 0);
				const float* sc = &c[HOST_D3DVS_SCREENSPACE_SCALE_BASE * 4];
				const float* so = &c[HOST_D3DVS_SCREENSPACE_OFFSET_BASE * 4];
				fprintf(s_log, " ssScale %.9g %.9g %.4g %.4g ssOffset %.9g %.9g %.4g %.4g", sc[0], sc[1], sc[2], sc[3],
					so[0], so[1], so[2], so[3]);
			}
			// Vertex layout as the host feeds it (D3D9-style elements: stream/offset/type/usage), and whether the normal
			// was a packed Xbox NORMPACKED3 kept as R11G11B10. Printed when the declaration changes.
			if (ps.vertexDeclaration != s_lastDecl && Valid(ps.vertexDeclaration))
			{
				s_lastDecl = ps.vertexDeclaration;
				const GuestVertexDeclaration* d = ps.vertexDeclaration;
				fprintf(s_log, "\n    decl %016llX packedNormal %d:", (unsigned long long)d->hash, d->hasR11G11B10Normal);
				for (uint32_t i = 0; i < d->vertexElementCount && d->vertexElements; i++)
				{
					const auto& e = d->vertexElements[i];
					if (e.Stream == 0xFF)
						break;
					fprintf(s_log, " [s%u +%u type %u usage %u/%u]", e.Stream, e.Offset, e.Type, e.Usage, e.UsageIndex);
				}
				// Xbox side: per stream, whether the host converts it on the CPU (patch), the host stride, and each
				// element's Xbox type/size (e.g. 0x16 = NORMPACKED3, 4 bytes, expanded to FLOAT3).
				if (s_vsHandle != 0)
				{
					auto* host = XSR_HostGetVertexDeclaration((size_t)g_memory.Translate(s_vsHandle),
						s_vsMode == VertexShaderMode::FixedFunction);
					if (host != nullptr)
					{
						for (UINT st = 0; st < host->NumberOfVertexStreams && st < X_VSH_MAX_STREAMS; st++)
						{
							const auto& info = host->VertexStreams[st];
							fprintf(s_log, "\n      xbox stream %u (index %u): patch %d host stride %u:", st, info.XboxStreamIndex,
								info.NeedPatch, info.HostVertexStride);
							for (DWORD el = 0; el < info.NumberOfVertexElements && el < X_VSH_MAX_ATTRIBUTES; el++)
								fprintf(s_log, " [xbox 0x%X %ub -> host %u %ub]", info.VertexElements[el].XboxType,
									info.VertexElements[el].XboxByteSize, info.VertexElements[el].HostDataType,
									info.VertexElements[el].HostByteSize);
						}
					}
				}
			}
			// Programmable (VS type 2) draws: dump the vertex shader constants they read. The first such draw lists every
			// non-zero register; later ones only the registers that changed. Xbox numbering: c-96..c95 (host index
			// minus 96); c-38/c-37 are the viewport scale/offset the shaders use for oPos.
			if (ps.vertexShaderType == VertexShaderMode::ShaderProgram)
			{
				if (Valid(ps.vertexShader) && ps.vertexShader->runtimeHash != 0)
					s_vsHashes.insert(ps.vertexShader->runtimeHash);
				const float* c = reinterpret_cast<const float*>(g_vertexShaderConstants);
				fprintf(s_log, "\n    vsconst:");
				for (int r = 0; r < X_D3DVS_CONSTREG_COUNT; r++)
				{
					const float* v = &c[r * 4];
					if (memcmp(v, s_vsPrev[r], sizeof(float) * 4) == 0)
						continue;
					memcpy(s_vsPrev[r], v, sizeof(float) * 4);
					fprintf(s_log, " c%d=(%.4g %.4g %.4g %.4g)", r - 96, v[0], v[1], v[2], v[3]);
				}
			}
			// DrawPrimitiveUP carries its vertices in the command: print the first vertex's raw dwords (position,
			// colours, texcoords depending on the format) to spot e.g. a zero diffuse alpha.
			if (cmd.type == RenderCommandType::DrawPrimitiveUP && cmd.drawPrimitiveUP.vertexStreamZeroData != nullptr)
			{
				// Small draws (sprites, glyph quads: 4 vertices) print every vertex, so the quad's screen rectangle and
				// texcoord range can be checked against the texture.
				const uint32_t fullStride = cmd.drawPrimitiveUP.vertexStreamZeroStride;
				const uint32_t stride = std::min(fullStride, 48u);
				const uint32_t vertices = (count <= 4 && fullStride != 0) ? std::min(count, cmd.drawPrimitiveUP.vertexStreamZeroSize / fullStride) : 1;
				for (uint32_t v = 0; v < std::max(vertices, 1u); v++)
				{
					fprintf(s_log, " | v%u stride %u:", v, fullStride);
					for (uint32_t i = 0; i + 4 <= stride; i += 4)
					{
						uint32_t dword;
						memcpy(&dword, cmd.drawPrimitiveUP.vertexStreamZeroData + v * fullStride + i, 4);
						fprintf(s_log, " %08X", dword);
					}
				}
			}
			// Small indexed draws (HUD boxes, sprites from a vertex buffer): print the vertices the indices refer to,
			// read from the buffer's CPU copy (stream 0 only; the raw Xbox layout, positions first for screen-space
			// HUD vertices). Same "| v<n> stride <s>:" format as above.
			if (cmd.type == RenderCommandType::DrawIndexedPrimitive && count <= 8 && s_stream0Stride != 0 &&
				Readable(s_stream0, sizeof(GuestBuffer)) && Readable(s_stream0->mappedMemory, s_stream0->dataSize))
			{
				const auto& dip = cmd.drawIndexedPrimitive;
				const int16_t* indices = dip.pIndexData;
				if (!Valid(indices) && Readable(dip.indexBuffer, sizeof(GuestBuffer)))
					indices = static_cast<const int16_t*>(dip.indexBuffer->mappedMemory);
				if (!Readable(indices ? indices + dip.startIndex : nullptr, count * sizeof(int16_t)))
					indices = nullptr;
				const uint32_t stride = std::min(s_stream0Stride, 48u);
				for (uint32_t v = 0; indices != nullptr && v < count; v++)
				{
					const int64_t vertex = int64_t(dip.baseVertexIndex) + uint16_t(indices[dip.startIndex + v]);
					const uint64_t offset = uint64_t(vertex) * s_stream0Stride;
					if (vertex < 0 || offset + stride > s_stream0->dataSize)
						break;
					fprintf(s_log, " | v%u stride %u:", v, s_stream0Stride);
					for (uint32_t i = 0; i + 4 <= stride; i += 4)
					{
						uint32_t dword;
						memcpy(&dword, static_cast<const uint8_t*>(s_stream0->mappedMemory) + offset + i, 4);
						fprintf(s_log, " %08X", dword);
					}
				}
			}
			fprintf(s_log, "\n");
			break;
		}
		default:
			break;
		}
		fflush(s_log); // keep what was written if something crashes mid-frame
	}

	// Per-draw capture ("steps"): after every draw into the back buffer, copy a region of it into a readback buffer,
	// written as steps/D<draw>.dds (same numbers as the D lines in trace.txt). Stepping through them shows which draw
	// changes the picture and how. Region in host pixels: HEROES_TRACE_REGION=x,y,w,h (default: Story select's
	// Team Sonic panel at 1920x1080). Capped at 600 steps (~1 MB each with the default region).
	static void AfterCommand(const RenderCommand& cmd)
	{
		if (!s_active)
			return;
		if (cmd.type != RenderCommandType::DrawPrimitive && cmd.type != RenderCommandType::DrawIndexedPrimitive &&
			cmd.type != RenderCommandType::DrawPrimitiveUP)
			return;
		if (g_renderTarget != g_backBuffer || g_backBuffer->texture == nullptr || s_stepCount >= 600)
			return;

		static int rx = 180, ry = 180, rw = 400, rh = 600;
		static const bool s_parsed = [] {
			if (const char* v = getenv("HEROES_TRACE_REGION"))
				sscanf(v, "%d,%d,%d,%d", &rx, &ry, &rw, &rh);
			return true;
		}();
		(void)s_parsed;

		const bool intermediary = g_backBuffer->texture == g_intermediaryBackBufferTexture.get();
		const int texW = (int)(intermediary ? g_intermediaryBackBufferTextureWidth : g_swapChain->getWidth());
		const int texH = (int)(intermediary ? g_intermediaryBackBufferTextureHeight : g_swapChain->getHeight());
		const int x0 = std::clamp(rx, 0, texW - 1), y0 = std::clamp(ry, 0, texH - 1);
		const int x1 = std::clamp(rx + rw, x0 + 1, texW), y1 = std::clamp(ry + rh, y0 + 1, texH);

		if (s_stepCount == 0)
		{
			std::error_code ec;
			std::filesystem::create_directories(s_dir / "steps", ec);
			fprintf(s_log, "steps: region %d,%d %dx%d of the back buffer after each draw into it\n", x0, y0, x1 - x0, y1 - y0);
		}
		s_stepCount++;

		Readback rb;
		rb.id = -2;
		rb.name = fmt::format("steps/D{:04}.dds", s_drawIndex - 1);
		rb.format = g_backBuffer->format;
		rb.width = uint32_t(x1 - x0);
		rb.height = uint32_t(y1 - y0);
		rb.rows = rb.height;
		rb.tightRowBytes = rb.width * RenderFormatSize(rb.format);
		rb.rowPitch = (rb.tightRowBytes + PITCH_ALIGNMENT - 1) & ~(PITCH_ALIGNMENT - 1);
		rb.buffer = g_device->createBuffer(RenderBufferDesc::ReadbackBuffer(uint64_t(rb.rowPitch) * rb.rows));

		AddBarrier(g_backBuffer, RenderTextureLayout::COPY_SOURCE);
		FlushBarriers();
		const RenderBox box(x0, y0, x1, y1);
		g_commandLists[g_frame]->copyTextureRegion(
			RenderTextureCopyLocation::PlacedFootprint(rb.buffer.get(), rb.format, rb.width, rb.height, 1,
				rb.rowPitch / RenderFormatSize(rb.format), 0),
			RenderTextureCopyLocation::Subresource(g_backBuffer->texture, 0), 0, 0, 0, &box);
		AddBarrier(g_backBuffer, RenderTextureLayout::COLOR_WRITE); // back to drawing
		FlushBarriers();
		s_readbacks.push_back(std::move(rb));
	}

	static bool CanRead(RenderFormat format)
	{
		switch (format)
		{
		case RenderFormat::B8G8R8A8_UNORM:
		case RenderFormat::R8G8B8A8_UNORM:
		case RenderFormat::BC1_UNORM:
		case RenderFormat::BC2_UNORM:
		case RenderFormat::BC3_UNORM:
			return true;
		default:
			return false;
		}
	}

	static void QueueOne(int id, RenderTexture* texture, RenderFormat format, uint32_t width, uint32_t height)
	{
		const uint32_t blockWidth = RenderFormatBlockWidth(format);
		const uint32_t blockBytes = RenderFormatSize(format);
		const uint32_t cols = (width + blockWidth - 1) / blockWidth;
		Readback rb;
		rb.id = id;
		rb.format = format;
		rb.width = width;
		rb.height = height;
		rb.rows = (height + blockWidth - 1) / blockWidth;
		rb.tightRowBytes = cols * blockBytes;
		rb.rowPitch = (rb.tightRowBytes + PITCH_ALIGNMENT - 1) & ~(PITCH_ALIGNMENT - 1);
		rb.buffer = g_device->createBuffer(RenderBufferDesc::ReadbackBuffer(uint64_t(rb.rowPitch) * rb.rows));
		g_commandLists[g_frame]->copyTextureRegion(
			RenderTextureCopyLocation::PlacedFootprint(rb.buffer.get(), format, width, height, 1, rb.rowPitch / blockBytes * blockWidth, 0),
			RenderTextureCopyLocation::Subresource(texture, 0));
		s_readbacks.push_back(std::move(rb));
	}

	// Called at the end of the recorded frame, before its command list is submitted: copy every traced texture
	// (and the frame) into readback buffers.
	static void QueueReadbacks()
	{
		if (!s_active)
			return;

		std::vector<std::pair<GuestBaseTexture*, int>> readable;
		for (int id = 0; id < (int)s_textures.size(); id++)
		{
			GuestBaseTexture* t = s_textures[id];
			if (t == nullptr)
				continue; // destroyed during the frame
			if (t->texture == nullptr || IsStaleAliasSurface(t) || t->width == 0 || t->height == 0)
			{
				fprintf(s_log, "readback T%d skipped: no live GPU texture\n", id);
				continue;
			}
			if (!CanRead(t->format))
			{
				fprintf(s_log, "readback T%d skipped: host format %d not supported by the dump\n", id, (int)t->format);
				continue;
			}
			AddBarrier(t, RenderTextureLayout::COPY_SOURCE);
			readable.emplace_back(t, id);
		}
		FlushBarriers();
		for (auto [t, id] : readable)
		{
			uint32_t width = t->width, height = t->height;
			if (t == g_backBuffer)
			{
				// The back buffer's width/height are the viewport size, not its texture's size.
				const bool intermediary = t->texture == g_intermediaryBackBufferTexture.get();
				width = intermediary ? g_intermediaryBackBufferTextureWidth : g_swapChain->getWidth();
				height = intermediary ? g_intermediaryBackBufferTextureHeight : g_swapChain->getHeight();
			}
			QueueOne(id, t->texture, t->format, width, height);
		}
		fflush(s_log);
	}

	static void WriteDDS(const Readback& rb, const uint8_t* data)
	{
		const std::string name = !rb.name.empty() ? rb.name : rb.id < 0 ? "frame.dds" : fmt::format("T{}.dds", rb.id);
		FILE* f = fopen((s_dir / name).string().c_str(), "wb");
		if (f == nullptr)
			return;

		uint32_t h[32] = {}; // DDS_HEADER (124 bytes) after the magic
		h[0] = 124;
		h[1] = 0x1 | 0x2 | 0x4 | 0x1000; // CAPS | HEIGHT | WIDTH | PIXELFORMAT
		h[2] = rb.height;
		h[3] = rb.width;
		h[4] = rb.tightRowBytes;
		h[18] = 32; // DDS_PIXELFORMAT.dwSize
		h[26] = 0x1000; // DDSCAPS_TEXTURE
		switch (rb.format)
		{
		case RenderFormat::B8G8R8A8_UNORM:
			h[19] = 0x41; h[21] = 32; h[22] = 0x00FF0000; h[23] = 0x0000FF00; h[24] = 0x000000FF; h[25] = 0xFF000000; break;
		case RenderFormat::R8G8B8A8_UNORM:
			h[19] = 0x41; h[21] = 32; h[22] = 0x000000FF; h[23] = 0x0000FF00; h[24] = 0x00FF0000; h[25] = 0xFF000000; break;
		case RenderFormat::BC1_UNORM: h[19] = 0x4; memcpy(&h[20], "DXT1", 4); break;
		case RenderFormat::BC2_UNORM: h[19] = 0x4; memcpy(&h[20], "DXT3", 4); break;
		case RenderFormat::BC3_UNORM: h[19] = 0x4; memcpy(&h[20], "DXT5", 4); break;
		default: break;
		}
		fwrite("DDS ", 1, 4, f);
		fwrite(h, 4, 31, f);
		for (uint32_t row = 0; row < rb.rows; row++)
			fwrite(data + size_t(row) * rb.rowPitch, 1, rb.tightRowBytes, f);
		fclose(f);
	}

	// Called after the recorded frame was submitted: wait for the GPU, then write the files and stop.
	static void Finish()
	{
		if (!s_active)
			return;

		// The fence's event is auto-reset, so it can only be waited on once: mark this frame as already waited for.
		g_queue->waitForCommandFence(g_commandFences[g_frame].get());
		g_commandListStates[g_frame] = false;

		for (auto& rb : s_readbacks)
		{
			if (auto* data = (const uint8_t*)rb.buffer->map())
			{
				WriteDDS(rb, data);
				rb.buffer->unmap();
			}
		}
		// The Xbox vertex shader programs (microcode, as the game loaded them) used by programmable draws.
		{
			std::lock_guard l(g_vsProgramsMutex);
			for (uint64_t hash : s_vsHashes)
			{
				auto it = g_vsPrograms.find(hash);
				if (it == g_vsPrograms.end())
					continue;
				if (FILE* f = fopen((s_dir / fmt::format("vs_{:016X}.bin", hash)).string().c_str(), "wb"))
				{
					fwrite(it->second.data(), 1, it->second.size(), f);
					fclose(f);
				}
			}
		}
		fprintf(s_log, "%u draws, %zu textures, %zu read back\n", s_drawIndex, s_textures.size(), s_readbacks.size());
		fclose(s_log);
		s_log = nullptr;
		s_readbacks.clear();
		s_active = false;
		LOGFN("[frametrace] done: {} draws, {} textures", s_drawIndex, s_textures.size());
	}
}
