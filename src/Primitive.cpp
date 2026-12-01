#include "Primitive.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

#include "meshoptimizer.h"
#include "tiny_gltf_v3.h"

#include "GLTFScene.h"

namespace Scene
{
	namespace
	{
		// One component as a float: integers as normalised, as morph target deltas and animated rotations may be.
		bool ComponentAsFloat(int32_t componentType, const uint8_t *component, float &value)
		{
			switch (componentType)
			{
				case TG3_COMPONENT_TYPE_FLOAT:
					value = *reinterpret_cast<const float *>(component);
					return true;
				case TG3_COMPONENT_TYPE_UNSIGNED_BYTE:
					value = *component / 255.0f;
					return true;
				case TG3_COMPONENT_TYPE_UNSIGNED_SHORT:
					value = *reinterpret_cast<const uint16_t *>(component) / 65535.0f;
					return true;
				case TG3_COMPONENT_TYPE_BYTE:
					value = std::max(*reinterpret_cast<const int8_t *>(component) / 127.0f, -1.0f);
					return true;
				case TG3_COMPONENT_TYPE_SHORT:
					value = std::max(*reinterpret_cast<const int16_t *>(component) / 32767.0f, -1.0f);
					return true;
				default:
					return false;
			}
		}

		// The bytes a buffer view holds from offset on, or null when they are not all there.
		const uint8_t *BufferViewData(const tg3_model &model, int32_t bufferView, uint64_t offset, uint64_t bytes)
		{
			if (bufferView < 0 || (uint32_t) bufferView >= model.buffer_views_count)
				return nullptr;
			const tg3_buffer_view &bv = model.buffer_views[bufferView];
			if (bv.buffer < 0 || (uint32_t) bv.buffer >= model.buffers_count)
				return nullptr;
			const tg3_buffer &buf = model.buffers[bv.buffer];
			if (bv.byte_offset + offset + bytes > buf.data.count)
				return nullptr;
			return buf.data.data + bv.byte_offset + offset;
		}
	} // namespace

	// A sparse accessor starts from its buffer view, or from zeros without one, and then has its listed elements
	// replaced (morph targets are often written this way, as most of their deltas are zero).
	bool ReadAccessorAsFloat(const tg3_model &model,
							 int32_t accessorIndex,
							 int32_t expectedNumComponents,
							 std::vector<float> &out)
	{
		if (accessorIndex < 0 || (uint32_t) accessorIndex >= model.accessors_count)
			return false;

		const tg3_accessor &acc = model.accessors[accessorIndex];
		const int32_t numComponents = tg3_num_components(acc.type);
		const int32_t componentSize = tg3_component_size(acc.component_type);
		if (numComponents != expectedNumComponents || componentSize <= 0)
			return false;

		out.assign((size_t) acc.count * numComponents, 0.0f);

		if (acc.buffer_view >= 0)
		{
			if ((uint32_t) acc.buffer_view >= model.buffer_views_count)
				return false;
			const tg3_buffer_view &bv = model.buffer_views[acc.buffer_view];
			const int32_t stride = tg3_accessor_byte_stride(&acc, &bv);
			if (stride <= 0)
				return false;
			const uint64_t bytes = acc.count == 0 ? 0 : (acc.count - 1) * stride + numComponents * componentSize;
			const uint8_t *base = BufferViewData(model, acc.buffer_view, acc.byte_offset, bytes);
			if (base == nullptr)
				return false;

			for (uint64_t i = 0; i < acc.count; ++i)
			{
				const uint8_t *elem = base + i * stride;
				for (int32_t c = 0; c < numComponents; ++c)
				{
					if (!ComponentAsFloat(acc.component_type, elem + c * componentSize, out[(size_t) i * numComponents + c]))
						return false;
				}
			}
		}
		else if (!acc.sparse.is_sparse)
			return false;

		if (acc.sparse.is_sparse && acc.sparse.count > 0)
		{
			const uint64_t count = (uint64_t) acc.sparse.count;
			const int32_t indexSize = tg3_component_size(acc.sparse.indices.component_type);
			const uint64_t elementSize = (uint64_t) numComponents * componentSize;
			const uint8_t *indices =
					indexSize > 0 ? BufferViewData(model, acc.sparse.indices.buffer_view, acc.sparse.indices.byte_offset,
												   count * indexSize)
								  : nullptr;
			const uint8_t *values =
					BufferViewData(model, acc.sparse.values.buffer_view, acc.sparse.values.byte_offset, count * elementSize);
			if (indices == nullptr || values == nullptr)
				return false;

			for (uint64_t k = 0; k < count; ++k)
			{
				const uint8_t *indexPtr = indices + k * indexSize;
				uint64_t index;
				switch (acc.sparse.indices.component_type)
				{
					case TG3_COMPONENT_TYPE_UNSIGNED_BYTE:
						index = *indexPtr;
						break;
					case TG3_COMPONENT_TYPE_UNSIGNED_SHORT:
						index = *reinterpret_cast<const uint16_t *>(indexPtr);
						break;
					case TG3_COMPONENT_TYPE_UNSIGNED_INT:
						index = *reinterpret_cast<const uint32_t *>(indexPtr);
						break;
					default:
						return false;
				}
				if (index >= acc.count)
					return false;
				const uint8_t *elem = values + k * elementSize;
				for (int32_t c = 0; c < numComponents; ++c)
				{
					if (!ComponentAsFloat(acc.component_type, elem + c * componentSize, out[index * numComponents + c]))
						return false;
				}
			}
		}

		return true;
	}

	bool ReadAccessorAsIndices(const tg3_model &model,
							   int32_t accessorIndex,
							   std::vector<uint32_t> &out)
	{
		if (accessorIndex < 0 || (uint32_t) accessorIndex >= model.accessors_count)
			return false;

		const tg3_accessor &acc = model.accessors[accessorIndex];
		if (acc.buffer_view < 0 || (uint32_t) acc.buffer_view >= model.buffer_views_count)
			return false;

		const tg3_buffer_view &bv = model.buffer_views[acc.buffer_view];
		if (bv.buffer < 0 || (uint32_t) bv.buffer >= model.buffers_count)
			return false;

		const tg3_buffer &buf = model.buffers[bv.buffer];

		int32_t componentSize = tg3_component_size(acc.component_type);
		int32_t stride = tg3_accessor_byte_stride(&acc, &bv);
		if (componentSize < 0 || stride <= 0)
			return false;

		const uint8_t *base = buf.data.data + bv.byte_offset + acc.byte_offset;

		out = std::vector<uint32_t>((size_t) acc.count);

		for (uint64_t i = 0; i < acc.count; ++i)
		{
			const uint8_t *elem = base + i * stride;

			switch (acc.component_type)
			{
				case TG3_COMPONENT_TYPE_UNSIGNED_BYTE:
					out[i] = *elem;
					break;
				case TG3_COMPONENT_TYPE_UNSIGNED_SHORT:
					out[i] = *reinterpret_cast<const uint16_t *>(elem);
					break;
				case TG3_COMPONENT_TYPE_UNSIGNED_INT:
					out[i] = *reinterpret_cast<const uint32_t *>(elem);
					break;
				default:
					return false;
			}
		}

		return true;
	}

	bool ReadAccessorAsUInts(const tg3_model &model,
							 int32_t accessorIndex,
							 int32_t expectedNumComponents,
							 std::vector<uint32_t> &out)
	{
		if (accessorIndex < 0 || (uint32_t) accessorIndex >= model.accessors_count)
			return false;

		const tg3_accessor &acc = model.accessors[accessorIndex];
		if (acc.buffer_view < 0 || (uint32_t) acc.buffer_view >= model.buffer_views_count)
			return false;

		const tg3_buffer_view &bv = model.buffer_views[acc.buffer_view];
		if (bv.buffer < 0 || (uint32_t) bv.buffer >= model.buffers_count)
			return false;

		const tg3_buffer &buf = model.buffers[bv.buffer];

		const int32_t numComponents = tg3_num_components(acc.type);
		const int32_t componentSize = tg3_component_size(acc.component_type);
		const int32_t stride = tg3_accessor_byte_stride(&acc, &bv);
		if (numComponents != expectedNumComponents || componentSize < 0 || stride <= 0)
			return false;

		const uint8_t *base = buf.data.data + bv.byte_offset + acc.byte_offset;

		out = std::vector<uint32_t>((size_t) acc.count * numComponents);

		for (uint64_t i = 0; i < acc.count; ++i)
		{
			const uint8_t *elem = base + i * stride;
			for (int32_t c = 0; c < numComponents; ++c)
			{
				const uint8_t *compPtr = elem + c * componentSize;
				uint32_t value = 0;
				switch (acc.component_type)
				{
					case TG3_COMPONENT_TYPE_UNSIGNED_BYTE:
						value = *compPtr;
						break;
					case TG3_COMPONENT_TYPE_UNSIGNED_SHORT:
						value = *reinterpret_cast<const uint16_t *>(compPtr);
						break;
					case TG3_COMPONENT_TYPE_UNSIGNED_INT:
						value = *reinterpret_cast<const uint32_t *>(compPtr);
						break;
					default:
						return false;
				}
				out[(size_t) i * numComponents + c] = value;
			}
		}

		return true;
	}

	static int32_t FindAttribute(const tg3_primitive &prim, const char *attrName)
	{
		for (uint32_t i = 0; i < prim.attributes_count; ++i)
		{
			if (tg3_str_equals_cstr(prim.attributes[i].key, attrName))
				return prim.attributes[i].value;
		}
		return -1;
	}

	Primitive::Primitive(const tg3_model &model, const tg3_primitive &prim) :
		materialIndex(prim.material)
	{
		// POSITION and NORMAL are required, so a missing one is a load error.
		// TEXCOORD_0 and indices are optional: without UVs every vertex gets
		// (0, 0), without indices the vertices are taken as a triangle list.
		// TANGENT is not read from the source -- glTF's tangent data is
		// frequently missing or low quality, so it's always generated (see
		// GenerateTangents).
		int32_t posAccessor = FindAttribute(prim, "POSITION");
		if (!ReadAccessorAsFloat(model, posAccessor, 3, positions))
		{
			fprintf(stderr, "Primitive missing/invalid POSITION attribute\n");
			return;
		}

		const size_t vertexCount = GetVertexCount();

		int32_t normalAccessor = FindAttribute(prim, "NORMAL");
		if (!ReadAccessorAsFloat(model, normalAccessor, 3, normals) || normals.size() != vertexCount * 3)
		{
			fprintf(stderr, "Primitive missing/invalid NORMAL attribute\n");
			positions.clear();
			normals.clear();
			return;
		}

		ReadSkinWeights(model, prim);
		ReadMorphTargets(model, prim);

		// The material's UV set and KHR_texture_transform, baked in here so the renderer needs neither.
		// Before the tangents, which then follow the transformed UVs as normal maps expect.
		const UVTransform uvTransform = ReadUVTransform(model, prim.material);
		char uvName[32];
		snprintf(uvName, sizeof(uvName), "TEXCOORD_%d", uvTransform.texCoord);
		int32_t uvAccessor = FindAttribute(prim, uvName);
		if (uvAccessor < 0 && uvTransform.texCoord != 0)
		{
			fprintf(stderr, "Primitive has no %s for its material, using TEXCOORD_0\n", uvName);
			uvAccessor = FindAttribute(prim, "TEXCOORD_0");
		}
		hasTexCoord0 = uvAccessor >= 0 && ReadAccessorAsFloat(model, uvAccessor, 2, texCoord0) &&
					   texCoord0.size() == vertexCount * 2;
		if (!hasTexCoord0)
		{
			if (uvAccessor >= 0)
				fprintf(stderr, "Primitive has an invalid TEXCOORD attribute, using UV (0, 0)\n");
			texCoord0.assign(vertexCount * 2, 0.0f);
		}
		else if (!uvTransform.IsIdentity())
		{
			const float *m = uvTransform.m;
			for (size_t v = 0; v < vertexCount; ++v)
			{
				const float u = texCoord0[v * 2 + 0];
				const float w = texCoord0[v * 2 + 1];
				texCoord0[v * 2 + 0] = m[0] * u + m[2] * w + m[4];
				texCoord0[v * 2 + 1] = m[1] * u + m[3] * w + m[5];
			}
		}

		if (prim.indices >= 0)
		{
			ReadAccessorAsIndices(model, prim.indices, indices);
		}
		else
		{
			// Non-indexed: every three vertices are a triangle.
			indices.resize(vertexCount - vertexCount % 3);
			for (size_t i = 0; i < indices.size(); ++i)
				indices[i] = static_cast<uint32_t>(i);
		}
		if (indices.empty())
			return;

		if (hasTexCoord0)
			GenerateTangents();
		else
			GenerateTangentsFromNormals();
		BuildMeshlets();
	}

	// JOINTS_0 and WEIGHTS_0, the first four influences of each vertex. More sets (JOINTS_1...) are left out, and
	// the weights are renormalised over the four kept, as exporters do not always make them sum to 1.
	void Primitive::ReadSkinWeights(const tg3_model &model, const tg3_primitive &prim)
	{
		const int32_t jointsAccessor = FindAttribute(prim, "JOINTS_0");
		const int32_t weightsAccessor = FindAttribute(prim, "WEIGHTS_0");
		if (jointsAccessor < 0 && weightsAccessor < 0)
			return;

		const size_t vertexCount = GetVertexCount();
		std::vector<uint32_t> sourceJoints;
		std::vector<float> sourceWeights;
		if (!ReadAccessorAsUInts(model, jointsAccessor, kMaxVertexInfluences, sourceJoints) ||
			!ReadAccessorAsFloat(model, weightsAccessor, kMaxVertexInfluences, sourceWeights) ||
			sourceJoints.size() != vertexCount * kMaxVertexInfluences ||
			sourceWeights.size() != vertexCount * kMaxVertexInfluences)
		{
			fprintf(stderr, "Primitive has missing or invalid JOINTS_0 / WEIGHTS_0, so no skin can deform it\n");
			return;
		}
		if (FindAttribute(prim, "JOINTS_1") >= 0)
			fprintf(stderr, "Primitive has more than %u joint influences per vertex, only the first %u are used\n",
					kMaxVertexInfluences, kMaxVertexInfluences);

		joints.resize(vertexCount * kMaxVertexInfluences);
		weights.resize(vertexCount * kMaxVertexInfluences);
		for (size_t v = 0; v < vertexCount; ++v)
		{
			float sum = 0.0f;
			for (uint32_t i = 0; i < kMaxVertexInfluences; ++i)
			{
				const size_t k = v * kMaxVertexInfluences + i;
				// A joint index that does not fit 16 bits is out of any real skin, so its weight is dropped.
				const bool fits = sourceJoints[k] <= UINT16_MAX;
				joints[k] = fits ? (uint16_t) sourceJoints[k] : 0;
				weights[k] = fits ? std::max(sourceWeights[k], 0.0f) : 0.0f;
				sum += weights[k];
			}
			// A vertex no joint holds follows the first joint fully.
			for (uint32_t i = 0; i < kMaxVertexInfluences; ++i)
			{
				const size_t k = v * kMaxVertexInfluences + i;
				weights[k] = sum > 0.0f ? weights[k] / sum : (i == 0 ? 1.0f : 0.0f);
			}
		}
	}

	// POSITION and NORMAL of each target. A target whose POSITION cannot be read drops all of them, as the animation
	// weights index the targets by position in the list; an unreadable NORMAL is left at zero.
	void Primitive::ReadMorphTargets(const tg3_model &model, const tg3_primitive &prim)
	{
		if (prim.targets_count == 0 || prim.targets == nullptr)
			return;

		const size_t vertexCount = GetVertexCount();
		const size_t targetFloats = vertexCount * 3;
		morphPositions.assign(prim.targets_count * targetFloats, 0.0f);
		morphNormals.assign(prim.targets_count * targetFloats, 0.0f);
		bool ignoredAttributes = false;
		std::vector<float> deltas;
		for (uint32_t t = 0; t < prim.targets_count; ++t)
		{
			const tg3_str_int_pair *attributes = prim.targets[t];
			const uint32_t attributeCount = prim.target_attribute_counts ? prim.target_attribute_counts[t] : 0;
			bool hasPosition = false;
			for (uint32_t a = 0; attributes && a < attributeCount; ++a)
			{
				const bool position = tg3_str_equals_cstr(attributes[a].key, "POSITION");
				const bool normal = tg3_str_equals_cstr(attributes[a].key, "NORMAL");
				if (!position && !normal)
				{
					ignoredAttributes |= !tg3_str_equals_cstr(attributes[a].key, "TANGENT");
					continue;
				}
				if (!ReadAccessorAsFloat(model, attributes[a].value, 3, deltas) || deltas.size() != targetFloats)
				{
					if (position)
						break;
					fprintf(stderr, "Primitive's morph target %u has an invalid NORMAL, so it does not bend normals\n", t);
					continue;
				}
				std::copy(deltas.begin(), deltas.end(), (position ? morphPositions : morphNormals).begin() + t * targetFloats);
				hasPosition |= position;
			}
			if (!hasPosition)
			{
				fprintf(stderr, "Primitive's morph target %u has no valid POSITION, so its targets are left out\n", t);
				morphPositions.clear();
				morphNormals.clear();
				return;
			}
		}
		if (ignoredAttributes)
			fprintf(stderr, "Primitive's morph targets move attributes besides POSITION and NORMAL, which are left out\n");
		morphTargetCount = prim.targets_count;
	}

	// Without UVs there is no texture-space direction to follow, so any tangent
	// perpendicular to the normal will do (Duff et al. 2017, "Building an
	// Orthonormal Basis, Revisited"). It only orients normal maps and
	// anisotropy, neither of which means anything without UVs.
	void Primitive::GenerateTangentsFromNormals()
	{
		const size_t vertexCount = GetVertexCount();
		tangents.resize(vertexCount * 4);
		for (size_t v = 0; v < vertexCount; ++v)
		{
			float nx = normals[v * 3 + 0];
			float ny = normals[v * 3 + 1];
			float nz = normals[v * 3 + 2];
			const float length = std::sqrt(nx * nx + ny * ny + nz * nz);
			if (length > 0.0f)
			{
				nx /= length;
				ny /= length;
				nz /= length;
			}
			else
			{
				nx = ny = 0.0f;
				nz = 1.0f;
			}

			const float sign = std::copysign(1.0f, nz);
			const float a = -1.0f / (sign + nz);
			const float b = nx * ny * a;
			tangents[v * 4 + 0] = 1.0f + sign * nx * nx * a;
			tangents[v * 4 + 1] = sign * b;
			tangents[v * 4 + 2] = -sign * nx;
			tangents[v * 4 + 3] = 1.0f;
		}
	}

	void Primitive::GenerateTangents()
	{
		if (indices.empty())
			return;

		size_t cornerCount = indices.size();

		// Deindex position/normal/uv to one entry per triangle corner --
		// meshopt_generateTangents' output is per-corner regardless of
		// whether its input is indexed, so building the remap input this
		// way lets each corner carry its own tangent independently.
		std::vector<float> cornerPositions(cornerCount * 3);
		std::vector<float> cornerNormals(cornerCount * 3);
		std::vector<float> cornerUVs(cornerCount * 2);
		// The skin influences go along, so that a vertex split at a UV seam keeps its joints, and so that two
		// vertices alike but for their influences stay apart.
		const bool skinned = HasSkinWeights();
		constexpr uint32_t n = kMaxVertexInfluences;
		std::vector<uint16_t> cornerJoints(skinned ? cornerCount * n : 0);
		std::vector<float> cornerWeights(skinned ? cornerCount * n : 0);

		for (size_t i = 0; i < cornerCount; ++i)
		{
			uint32_t v = indices[i];
			if (skinned)
			{
				std::copy_n(&joints[v * n], n, &cornerJoints[i * n]);
				std::copy_n(&weights[v * n], n, &cornerWeights[i * n]);
			}

			cornerPositions[i * 3 + 0] = positions[v * 3 + 0];
			cornerPositions[i * 3 + 1] = positions[v * 3 + 1];
			cornerPositions[i * 3 + 2] = positions[v * 3 + 2];

			cornerNormals[i * 3 + 0] = normals[v * 3 + 0];
			cornerNormals[i * 3 + 1] = normals[v * 3 + 1];
			cornerNormals[i * 3 + 2] = normals[v * 3 + 2];

			cornerUVs[i * 2 + 0] = texCoord0[v * 2 + 0];
			cornerUVs[i * 2 + 1] = texCoord0[v * 2 + 1];
		}

		std::vector<float> cornerTangents(cornerCount * 4);
		meshopt_generateTangents(cornerTangents.data(),
								 indices.data(),
								 cornerCount,
								 positions.data(),
								 GetVertexCount(),
								 3 * sizeof(float),
								 normals.data(),
								 3 * sizeof(float),
								 texCoord0.data(),
								 2 * sizeof(float),
								 0);

		// Re-weld: any corner whose position/normal/uv/tangent all match
		// another corner collapses back to one vertex; corners that only
		// match on position/normal/uv but disagree on tangent (UV seams)
		// become distinct vertices, and `indices` is rebuilt to reference
		// them correctly.
		meshopt_Stream streams[7] = {
				{ cornerPositions.data(), 3 * sizeof(float), 3 * sizeof(float) },
				{ cornerNormals.data(), 3 * sizeof(float), 3 * sizeof(float) },
				{ cornerUVs.data(), 2 * sizeof(float), 2 * sizeof(float) },
				{ cornerTangents.data(), 4 * sizeof(float), 4 * sizeof(float) },
		};
		size_t streamCount = 4;
		if (skinned)
		{
			streams[streamCount++] = { cornerJoints.data(), n * sizeof(uint16_t), n * sizeof(uint16_t) };
			streams[streamCount++] = { cornerWeights.data(), n * sizeof(float), n * sizeof(float) };
		}
		// With morph targets, the vertex each corner came from: two vertices alike at rest may part when morphed (a
		// closed eyelid's), so they never weld, and each new vertex takes its deltas from its source.
		const bool morphed = morphTargetCount > 0;
		if (morphed)
			streams[streamCount++] = { indices.data(), sizeof(uint32_t), sizeof(uint32_t) };

		std::vector<uint32_t> remap(cornerCount);
		size_t uniqueVertexCount =
				meshopt_generateVertexRemapMulti(remap.data(), nullptr, cornerCount, cornerCount, streams, streamCount);

		std::vector<float> newPositions(uniqueVertexCount * 3);
		std::vector<float> newNormals(uniqueVertexCount * 3);
		std::vector<float> newUVs(uniqueVertexCount * 2);
		std::vector<float> newTangents(uniqueVertexCount * 4);
		std::vector<uint32_t> newIndices(cornerCount);

		meshopt_remapVertexBuffer(newPositions.data(), cornerPositions.data(), cornerCount, 3 * sizeof(float), remap.data());
		meshopt_remapVertexBuffer(newNormals.data(), cornerNormals.data(), cornerCount, 3 * sizeof(float), remap.data());
		meshopt_remapVertexBuffer(newUVs.data(), cornerUVs.data(), cornerCount, 2 * sizeof(float), remap.data());
		meshopt_remapVertexBuffer(newTangents.data(), cornerTangents.data(), cornerCount, 4 * sizeof(float), remap.data());
		meshopt_remapIndexBuffer(newIndices.data(), nullptr, cornerCount, remap.data());
		if (skinned)
		{
			joints.resize(uniqueVertexCount * n);
			weights.resize(uniqueVertexCount * n);
			meshopt_remapVertexBuffer(joints.data(), cornerJoints.data(), cornerCount, n * sizeof(uint16_t), remap.data());
			meshopt_remapVertexBuffer(weights.data(), cornerWeights.data(), cornerCount, n * sizeof(float), remap.data());
		}

		if (morphed)
		{
			std::vector<uint32_t> source(uniqueVertexCount);
			meshopt_remapVertexBuffer(source.data(), indices.data(), cornerCount, sizeof(uint32_t), remap.data());
			const size_t oldVertexCount = GetVertexCount();
			auto remapDeltas = [&](std::vector<float> &deltas)
			{
				std::vector<float> remapped(morphTargetCount * uniqueVertexCount * 3);
				for (uint32_t t = 0; t < morphTargetCount; ++t)
					for (size_t v = 0; v < uniqueVertexCount; ++v)
						std::copy_n(&deltas[(t * oldVertexCount + source[v]) * 3], 3, &remapped[(t * uniqueVertexCount + v) * 3]);
				deltas = std::move(remapped);
			};
			remapDeltas(morphPositions);
			remapDeltas(morphNormals);
		}

		positions = std::move(newPositions);
		normals = std::move(newNormals);
		texCoord0 = std::move(newUVs);
		tangents = std::move(newTangents);
		indices = std::move(newIndices);
	}

	void Primitive::BuildMeshlets()
	{
		size_t maxMeshlets = meshopt_buildMeshletsBound(indices.size(), kMaxVerts, kMaxTris);

		std::vector<meshopt_Meshlet> rawMeshlets(maxMeshlets);
		std::vector<uint32_t> rawMeshletVertices(maxMeshlets * kMaxVerts);
		std::vector<uint8_t> rawMeshletTriangles(maxMeshlets * kMaxTris * 3);

		size_t meshletCount = meshopt_buildMeshlets(rawMeshlets.data(),
													rawMeshletVertices.data(),
													rawMeshletTriangles.data(),
													indices.data(),
													indices.size(),
													positions.data(),
													GetVertexCount(),
													3 * sizeof(float),
													kMaxVerts,
													kMaxTris,
													0.0f);

		const meshopt_Meshlet &last = rawMeshlets[meshletCount - 1];
		size_t usedMeshletVerts = last.vertex_offset + last.vertex_count;

		meshlets = std::vector<Meshlet>(meshletCount);
		meshletVertices = std::vector<uint32_t>(usedMeshletVerts);

		for (size_t i = 0; i < usedMeshletVerts; ++i)
			meshletVertices[i] = rawMeshletVertices[i];

		// Count total triangles across the meshlets we're keeping so the
		// packed-triangle buffer can be a single allocation.
		size_t totalTriangles = 0;
		for (size_t i = 0; i < meshletCount; ++i)
			totalTriangles += rawMeshlets[i].triangle_count;

		meshletTriangles = std::vector<uint32_t>(totalTriangles);

		size_t packedTriangleCursor = 0;
		for (size_t i = 0; i < meshletCount; ++i)
		{
			const meshopt_Meshlet &m = rawMeshlets[i];

			meshopt_Bounds bounds = meshopt_computeMeshletBounds(&rawMeshletVertices[m.vertex_offset],
																 &rawMeshletTriangles[m.triangle_offset],
																 m.triangle_count,
																 positions.data(),
																 GetVertexCount(),
																 3 * sizeof(float));

			Meshlet &g = meshlets[i];
			g.vertexOffset = m.vertex_offset;
			g.triangleOffset = static_cast<uint32_t>(packedTriangleCursor);
			g.vertexCount = m.vertex_count;
			g.triangleCount = m.triangle_count;
			g.boundingSphere[0] = bounds.center[0];
			g.boundingSphere[1] = bounds.center[1];
			g.boundingSphere[2] = bounds.center[2];
			g.boundingSphere[3] = bounds.radius;

			for (uint32_t t = 0; t < m.triangle_count; ++t)
			{
				const uint8_t *tri = &rawMeshletTriangles[m.triangle_offset + t * 3];
				meshletTriangles[packedTriangleCursor++] =
						uint32_t(tri[0]) | (uint32_t(tri[1]) << 8) | (uint32_t(tri[2]) << 16);
			}
		}
	}
}; // namespace Scene
