#pragma once

#include <stdint.h>
#include <stdio.h>

#include "Animation.h"
#include "Instance.h"
#include "Material.h"
#include "Mesh.h"

namespace Scene
{
	static constexpr size_t kMaxVerts = 64;
	static constexpr size_t kMaxTris = 126;
	static constexpr uint32_t kAsGroupSize = 32;

	enum SceneError : uint32_t
	{
		SCENE_OK = 0,
		SCENE_LOAD_FAILED = 1024
	};

	// A glTF camera. An orthographic one keeps only its name and clip planes.
	struct Camera
	{
		std::string name;
		bool perspective;
		float yFov; // radians
		float aspectRatio; // 0 = the viewport's
		float zNear;
		float zFar; // 0 = infinite
	};

	// A KHR_lights_punctual light. It sits at its node's origin and shines down the node's -Z (spot and
	// directional), and the node's scale does not change it.
	enum class PunctualLightType : uint32_t
	{
		Point,
		Spot,
		Directional
	};

	struct PunctualLight
	{
		std::string name;
		PunctualLightType type;
		float colour[3]; // linear
		float intensity; // candela (point, spot) or lux (directional)
		float range; // 0 = infinite
		float innerConeAngle; // radians, spot only
		float outerConeAngle;
	};

	// A glTF skin: the joint nodes that deform the meshes of the nodes that use it, each with the matrix that takes
	// the mesh from its bind pose into that joint's space.
	struct Skin
	{
		std::string name;
		int32_t skeleton; // the node the joints hang from, or -1
		std::vector<int32_t> joints; // nodes
		// Per joint, 12 floats in the ComposeTRS layout (identity when the file gives none).
		std::vector<float> inverseBindMatrices;
	};

	class GLTFScene
	{
	public:
		GLTFScene() = default;

		using ProgressCallback = void (*)(float progress, const char *stage, void *userData);

		static SceneError MakeGLTFScene(const char *filename,
										GLTFScene &scene,
										ProgressCallback onProgress = nullptr,
										void *userData = nullptr);

		const Mesh &GetMesh(size_t index) const
		{
			return meshes[index];
		}
		const Material &GetMaterial(size_t index) const
		{
			return materials[index];
		}
		const Instance &GetInstance(size_t index) const
		{
			return nodes[index];
		}
		// The node whose child a node is, or -1 for a root.
		int32_t GetParentIndex(size_t index) const
		{
			return parents[index];
		}
		const Animation &GetAnimation(size_t index) const
		{
			return animations[index];
		}
		size_t GetAnimationCount() const
		{
			return animations.size();
		}
		const Skin &GetSkin(size_t index) const
		{
			return skins[index];
		}
		size_t GetSkinCount() const
		{
			return skins.size();
		}
		const Camera &GetCamera(size_t index) const
		{
			return cameras[index];
		}
		size_t GetCameraCount() const
		{
			return cameras.size();
		}
		const PunctualLight &GetLight(size_t index) const
		{
			return lights[index];
		}
		size_t GetLightCount() const
		{
			return lights.size();
		}
		size_t GetMeshCount() const
		{
			return meshes.size();
		}
		size_t GetMaterialCount() const
		{
			return materials.size();
		}
		size_t GetInstanceCount() const
		{
			return nodes.size();
		}

		void Print() const
		{
			printf("Scene: %zu mesh(es)\n", meshes.size());
			for (size_t i = 0; i < meshes.size(); ++i)
			{
				const Mesh &mesh = meshes[i];
				printf("  [%zu] %s -- %zu primitive(s)\n",
					   i,
					   mesh.GetName().empty() ? "(unnamed)" : mesh.GetName().c_str(),
					   mesh.GetPrimitiveCount());

				const std::vector<Primitive> &prims = mesh.GetPrimitives();
				for (size_t p = 0; p < prims.size(); ++p)
				{
					const Primitive &prim = prims[p];
					printf("      [%zu] POSITION|NORMAL%s|TANGENT%s, %zu vert(s), %zu index(es), material %d\n",
						   p,
						   prim.HasTexCoord0() ? "|TEXCOORD_0" : "",
						   prim.HasIndices() ? "|INDICES" : "",
						   prim.GetVertexCount(),
						   prim.GetIndexCount(),
						   prim.GetMaterialIndex());
				}
			}

			printf("Materials: %zu\n", materials.size());
			for (size_t i = 0; i < materials.size(); ++i)
			{
				const Material &mat = materials[i];
				const float *baseColour = mat.GetBaseColour();
				static const char *const alphaModes[] = { "opaque", "mask", "blend" };
				printf("  [%zu] baseColour(%.2f, %.2f, %.2f, %.2f) roughness=%.2f metal=%.2f alpha=%s(%.2f) "
					   "transmission=%.2f ior=%.2f thinWalled=%s emissive(%.2f, %.2f, %.2f)x%.2f albedo=%s(%dx%d) roughMetal=%s(%dx%d) "
					   "normal=%s(%dx%d) emissive=%s(%dx%d)\n",
					   i,
					   baseColour[0],
					   baseColour[1],
					   baseColour[2],
					   baseColour[3],
					   mat.GetRoughness(),
					   mat.GetMetal(),
					   alphaModes[(uint32_t) mat.GetAlphaMode()],
					   mat.GetAlphaCutoff(),
					   mat.GetTransmission(),
					   mat.GetIor(),
					   mat.IsThinWalled() ? "yes" : "no",
					   mat.GetEmissive()[0],
					   mat.GetEmissive()[1],
					   mat.GetEmissive()[2],
					   mat.GetEmissiveStrength(),
					   mat.GetAlbedoTexture().IsValid() ? "yes" : "no",
					   mat.GetAlbedoTexture().GetWidth(),
					   mat.GetAlbedoTexture().GetHeight(),
					   mat.GetRoughMetalTexture().IsValid() ? "yes" : "no",
					   mat.GetRoughMetalTexture().GetWidth(),
					   mat.GetRoughMetalTexture().GetHeight(),
					   mat.GetNormalTexture().IsValid() ? "yes" : "no",
					   mat.GetNormalTexture().GetWidth(),
					   mat.GetNormalTexture().GetHeight(),
					   mat.GetEmissiveTexture().IsValid() ? "yes" : "no",
					   mat.GetEmissiveTexture().GetWidth(),
					   mat.GetEmissiveTexture().GetHeight());
			}
		}

	private:
		std::vector<Mesh> meshes;
		std::vector<Material> materials;
		std::vector<Instance> nodes;
		std::vector<int32_t> parents; // per node
		std::vector<Animation> animations;
		std::vector<Skin> skins;
		std::vector<Camera> cameras;
		std::vector<PunctualLight> lights;
	};


}; // namespace Scene
