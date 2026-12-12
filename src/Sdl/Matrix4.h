#pragma once
// 4x4 の行列 (3D の描画: gfx::DrawMesh・Model)
//
// 値は行ごとに並べる (m[行 * 4 + 列])。点は縦のベクトルとして右から掛ける (p' = M p。A * B は B の後に A をかける)。
// 座標は画面と同じく x が右・y が下で、z は奥 (画面の向こうが正)。角度はラジアン。
#include <array>
#include <cmath>

namespace tmg {

class Matrix4 {
public:
	std::array<float, 16> m{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };

	static Matrix4 Translate(float x, float y, float z) {
		Matrix4 r;
		r.m[3] = x;
		r.m[7] = y;
		r.m[11] = z;
		return r;
	}
	static Matrix4 Scale(float x, float y, float z) {
		Matrix4 r;
		r.m[0] = x;
		r.m[5] = y;
		r.m[10] = z;
		return r;
	}
	// x の軸で回す (正で y を z へ: 上が手前に来る)
	static Matrix4 RotateX(float radians) {
		const float c = std::cos(radians), s = std::sin(radians);
		Matrix4 r;
		r.m[5] = c;
		r.m[6] = -s;
		r.m[9] = s;
		r.m[10] = c;
		return r;
	}
	// y の軸で回す (正で z を x へ: 右が手前に来る)
	static Matrix4 RotateY(float radians) {
		const float c = std::cos(radians), s = std::sin(radians);
		Matrix4 r;
		r.m[0] = c;
		r.m[2] = s;
		r.m[8] = -s;
		r.m[10] = c;
		return r;
	}
	// z の軸で回す (正で x を y へ: 画面で時計回り)
	static Matrix4 RotateZ(float radians) {
		const float c = std::cos(radians), s = std::sin(radians);
		Matrix4 r;
		r.m[0] = c;
		r.m[1] = -s;
		r.m[4] = s;
		r.m[5] = c;
		return r;
	}
	// 四元数 (x, y, z, w。長さ 1) の回転
	static Matrix4 Rotate(float x, float y, float z, float w) {
		Matrix4 r;
		r.m[0] = 1 - 2 * (y * y + z * z);
		r.m[1] = 2 * (x * y - z * w);
		r.m[2] = 2 * (x * z + y * w);
		r.m[4] = 2 * (x * y + z * w);
		r.m[5] = 1 - 2 * (x * x + z * z);
		r.m[6] = 2 * (y * z - x * w);
		r.m[8] = 2 * (x * z - y * w);
		r.m[9] = 2 * (y * z + x * w);
		r.m[10] = 1 - 2 * (x * x + y * y);
		return r;
	}

	Matrix4 operator*(const Matrix4& o) const {
		Matrix4 r;
		for (int row = 0; row < 4; ++row) {
			for (int column = 0; column < 4; ++column) {
				float sum = 0;
				for (int k = 0; k < 4; ++k) { sum += m[(size_t)(row * 4 + k)] * o.m[(size_t)(k * 4 + column)]; }
				r.m[(size_t)(row * 4 + column)] = sum;
			}
		}
		return r;
	}

	// 点 (x, y, z, w) に掛けたもの
	std::array<float, 4> Apply(float x, float y, float z, float w = 1) const {
		std::array<float, 4> r{};
		for (size_t row = 0; row < 4; ++row) { r[row] = m[row * 4] * x + m[row * 4 + 1] * y + m[row * 4 + 2] * z + m[row * 4 + 3] * w; }
		return r;
	}

	Matrix4 Transposed() const {
		Matrix4 r;
		for (size_t row = 0; row < 4; ++row) {
			for (size_t column = 0; column < 4; ++column) { r.m[column * 4 + row] = m[row * 4 + column]; }
		}
		return r;
	}

	// 逆行列 (無ければ単位行列)
	Matrix4 Inverse() const {
		const auto& a = m;
		std::array<float, 16> inv{};
		inv[0] = a[5] * a[10] * a[15] - a[5] * a[11] * a[14] - a[9] * a[6] * a[15] + a[9] * a[7] * a[14] + a[13] * a[6] * a[11] - a[13] * a[7] * a[10];
		inv[4] = -a[4] * a[10] * a[15] + a[4] * a[11] * a[14] + a[8] * a[6] * a[15] - a[8] * a[7] * a[14] - a[12] * a[6] * a[11] + a[12] * a[7] * a[10];
		inv[8] = a[4] * a[9] * a[15] - a[4] * a[11] * a[13] - a[8] * a[5] * a[15] + a[8] * a[7] * a[13] + a[12] * a[5] * a[11] - a[12] * a[7] * a[9];
		inv[12] = -a[4] * a[9] * a[14] + a[4] * a[10] * a[13] + a[8] * a[5] * a[14] - a[8] * a[6] * a[13] - a[12] * a[5] * a[10] + a[12] * a[6] * a[9];
		inv[1] = -a[1] * a[10] * a[15] + a[1] * a[11] * a[14] + a[9] * a[2] * a[15] - a[9] * a[3] * a[14] - a[13] * a[2] * a[11] + a[13] * a[3] * a[10];
		inv[5] = a[0] * a[10] * a[15] - a[0] * a[11] * a[14] - a[8] * a[2] * a[15] + a[8] * a[3] * a[14] + a[12] * a[2] * a[11] - a[12] * a[3] * a[10];
		inv[9] = -a[0] * a[9] * a[15] + a[0] * a[11] * a[13] + a[8] * a[1] * a[15] - a[8] * a[3] * a[13] - a[12] * a[1] * a[11] + a[12] * a[3] * a[9];
		inv[13] = a[0] * a[9] * a[14] - a[0] * a[10] * a[13] - a[8] * a[1] * a[14] + a[8] * a[2] * a[13] + a[12] * a[1] * a[10] - a[12] * a[2] * a[9];
		inv[2] = a[1] * a[6] * a[15] - a[1] * a[7] * a[14] - a[5] * a[2] * a[15] + a[5] * a[3] * a[14] + a[13] * a[2] * a[7] - a[13] * a[3] * a[6];
		inv[6] = -a[0] * a[6] * a[15] + a[0] * a[7] * a[14] + a[4] * a[2] * a[15] - a[4] * a[3] * a[14] - a[12] * a[2] * a[7] + a[12] * a[3] * a[6];
		inv[10] = a[0] * a[5] * a[15] - a[0] * a[7] * a[13] - a[4] * a[1] * a[15] + a[4] * a[3] * a[13] + a[12] * a[1] * a[7] - a[12] * a[3] * a[5];
		inv[14] = -a[0] * a[5] * a[14] + a[0] * a[6] * a[13] + a[4] * a[1] * a[14] - a[4] * a[2] * a[13] - a[12] * a[1] * a[6] + a[12] * a[2] * a[5];
		inv[3] = -a[1] * a[6] * a[11] + a[1] * a[7] * a[10] + a[5] * a[2] * a[11] - a[5] * a[3] * a[10] - a[9] * a[2] * a[7] + a[9] * a[3] * a[6];
		inv[7] = a[0] * a[6] * a[11] - a[0] * a[7] * a[10] - a[4] * a[2] * a[11] + a[4] * a[3] * a[10] + a[8] * a[2] * a[7] - a[8] * a[3] * a[6];
		inv[11] = -a[0] * a[5] * a[11] + a[0] * a[7] * a[9] + a[4] * a[1] * a[11] - a[4] * a[3] * a[9] - a[8] * a[1] * a[7] + a[8] * a[3] * a[5];
		inv[15] = a[0] * a[5] * a[10] - a[0] * a[6] * a[9] - a[4] * a[1] * a[10] + a[4] * a[2] * a[9] + a[8] * a[1] * a[6] - a[8] * a[2] * a[5];
		const float det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
		Matrix4 r;
		if (det == 0 || !std::isfinite(det)) { return r; }
		for (size_t i = 0; i < 16; ++i) { r.m[i] = inv[i] / det; }
		return r;
	}
};

} // namespace tmg
