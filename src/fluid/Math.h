#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>

// Vectors, frames and random numbers for the fluid core. Nothing in src/fluid knows
// about Skyrim: metres, seconds, kilograms, cubic metres, z up.

namespace PourFX
{
	inline constexpr float kPi = std::numbers::pi_v<float>;
	inline constexpr float kMillilitre = 1e-6f;  // in cubic metres

	struct Vec3
	{
		float x{ 0.0f };
		float y{ 0.0f };
		float z{ 0.0f };

		constexpr Vec3  operator+(const Vec3& a_o) const { return { x + a_o.x, y + a_o.y, z + a_o.z }; }
		constexpr Vec3  operator-(const Vec3& a_o) const { return { x - a_o.x, y - a_o.y, z - a_o.z }; }
		constexpr Vec3  operator*(float a_s) const { return { x * a_s, y * a_s, z * a_s }; }
		constexpr Vec3& operator+=(const Vec3& a_o) { return *this = *this + a_o; }
		constexpr Vec3& operator-=(const Vec3& a_o) { return *this = *this - a_o; }
	};

	constexpr float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
	constexpr Vec3  Cross(const Vec3& a, const Vec3& b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
	inline float    Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }
	constexpr Vec3  Lerp(const Vec3& a, const Vec3& b, float t) { return a + (b - a) * t; }
	constexpr float Lerp(float a, float b, float t) { return a + (b - a) * t; }

	inline Vec3 Normalize(const Vec3& a, const Vec3& a_fallback)
	{
		const float length = Length(a);
		return length > 1e-6f ? a * (1.0f / length) : a_fallback;
	}

	// Any unit vector at a right angle to a unit vector.
	inline Vec3 Perpendicular(const Vec3& a)
	{
		return Normalize(Cross(a, std::abs(a.x) < 0.8f ? Vec3{ 1.0f, 0.0f, 0.0f } : Vec3{ 0.0f, 1.0f, 0.0f }), { 1.0f, 0.0f, 0.0f });
	}

	struct Frame
	{
		Vec3 x{ 1.0f, 0.0f, 0.0f };
		Vec3 y{ 0.0f, 1.0f, 0.0f };
		Vec3 z{ 0.0f, 0.0f, 1.0f };
	};

	// A right-handed frame with y along a_axis and x as close to a_hint as it gets,
	// so a tube framed bone by bone does not twist.
	inline Frame FrameAlong(const Vec3& a_axis, const Vec3& a_hint)
	{
		Frame frame;
		frame.y = a_axis;
		frame.x = Normalize(a_hint - a_axis * Dot(a_hint, a_axis), Perpendicular(a_axis));
		frame.z = Cross(frame.x, frame.y);
		return frame;
	}

	// A small, fast generator: the look needs variety, not quality.
	class Random
	{
	public:
		explicit Random(std::uint32_t a_seed = 0x9E3779B9u) :
			_state(a_seed ? a_seed : 1u) {}

		float Unit()  // 0 to 1
		{
			_state ^= _state << 13;
			_state ^= _state >> 17;
			_state ^= _state << 5;
			return static_cast<float>(_state >> 8) * (1.0f / 16777216.0f);
		}

		float Range(float a_low, float a_high) { return a_low + (a_high - a_low) * Unit(); }

	private:
		std::uint32_t _state;
	};

	// Smooth noise over time, -1 to 1, a new random value a_time = every whole number.
	inline float Noise(float a_time, std::uint32_t a_seed)
	{
		const auto hash = [&](std::int32_t a_i) {
			std::uint32_t h = static_cast<std::uint32_t>(a_i) * 374761393u + a_seed * 668265263u;
			h = (h ^ (h >> 13)) * 1274126177u;
			return static_cast<float>((h ^ (h >> 16)) & 0xFFFFFFu) * (2.0f / 16777215.0f) - 1.0f;
		};
		const float floor = std::floor(a_time);
		const float t = a_time - floor;
		const auto  i = static_cast<std::int32_t>(floor);
		return Lerp(hash(i), hash(i + 1), t * t * (3.0f - 2.0f * t));
	}

	inline float SphereRadius(float a_volume) { return std::cbrt(std::max(a_volume, 0.0f) * 0.75f / kPi); }
	inline float SphereVolume(float a_radius) { return 4.0f / 3.0f * kPi * a_radius * a_radius * a_radius; }
}
