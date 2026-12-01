#pragma once

#include <stdint.h>
#include <string>
#include <vector>

struct tg3_model;
struct tg3_animation;

namespace Scene
{
	// The node property a channel animates.
	enum class AnimationPath : uint32_t
	{
		Translation,
		Rotation, // quaternion xyzw
		Scale,
		Weights // the morph target weights of the node's mesh, one per target
	};

	enum class AnimationInterpolation : uint32_t
	{
		Linear, // rotations are slerped
		Step,
		CubicSpline
	};

	// Components per key of a path's values: 4 for a rotation, 3 for a translation or scale, and for weights as many
	// as the mesh has morph targets, which only the channel knows (0 here).
	inline uint32_t AnimationPathComponents(AnimationPath path)
	{
		return path == AnimationPath::Weights ? 0u : path == AnimationPath::Rotation ? 4u : 3u;
	}

	// A cubic spline has an in-tangent, the value and an out-tangent per key, the others the value only.
	inline uint32_t AnimationValuesPerKey(AnimationInterpolation interpolation)
	{
		return interpolation == AnimationInterpolation::CubicSpline ? 3u : 1u;
	}

	// The value of a channel's keys at time, held at the first and last key outside them. values holds
	// AnimationValuesPerKey * components floats per key, times one per key in increasing order, and out gets
	// components floats. Rotations come out normalised.
	void SampleAnimation(AnimationPath path,
						 AnimationInterpolation interpolation,
						 const float *times,
						 const float *values,
						 uint32_t keyCount,
						 uint32_t components,
						 float time,
						 float *out);

	// One glTF animation channel with its sampler's keys.
	struct AnimationChannel
	{
		int32_t node;
		AnimationPath path;
		AnimationInterpolation interpolation;
		uint32_t components; // per key value (AnimationPathComponents, or the morph target count for weights)
		std::vector<float> times;
		std::vector<float> values;
	};

	class Animation
	{
	public:
		// Keeps the channels on nodes' translation, rotation, scale and morph weights whose keys read correctly;
		// the rest are reported to stderr and dropped.
		Animation(const tg3_model &model, const tg3_animation &srcAnimation);

		const std::string &GetName() const
		{
			return name;
		}

		const std::vector<AnimationChannel> &GetChannels() const
		{
			return channels;
		}

		// The time of the last key of any channel.
		float GetDuration() const
		{
			return duration;
		}

	private:
		std::string name;
		std::vector<AnimationChannel> channels;
		float duration = 0.0f;
	};
}; // namespace Scene
