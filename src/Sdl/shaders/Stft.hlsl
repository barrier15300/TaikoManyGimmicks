// 譜面エディターのスペクトログラム (Editor/Spectrogram.cpp) を GPU で求める計算シェーダー (Sdl/GpuCompute.cpp)。
// 1 つのグループで 1 列: ハン窓をかけたサンプルを、共有メモリの中で基数 2 の FFT にかけ、段 (周波数の帯) ごとの力の平均を dB にして書く。
// CPU の計算 (Spectrogram::Build) と同じ式。compile_compute.sh で SPIR-V と DXIL にする
//
// 資源の置き場所は SDL_GPU の決まり (読むだけの記憶域は space0、書く記憶域は space1、定数は space2)

cbuffer Params : register(b0, space2)
{
	uint FftSize;     // 窓の大きさ (2 の累乗。4096 まで)
	uint Log2Size;    // その 2 を底とする対数
	uint Hop;         // ずらす幅 (サンプル)
	uint FrameCount;  // このまとまりの列の数
	int FirstSample;  // このまとまりの最初の列の窓の頭の、Samples の中の位置 (負なら 0 で埋める)
	uint SampleCount; // Samples の長さ
	uint Rows;        // 段の数
	uint Padding;
};

StructuredBuffer<float> Samples : register(t0, space0);
StructuredBuffer<float> Window : register(t1, space0);
StructuredBuffer<float4> Bands : register(t2, space0); // (最初の本, 最後の本, 本の位置, 使わない)
RWStructuredBuffer<float> Output : register(u0, space1); // [列 * Rows + 段] dB

#define THREADS 256
groupshared float2 Data[4096]; // (32KB。FFT の後は、x に力を入れて使い回す)

[numthreads(THREADS, 1, 1)]
void main(uint3 group : SV_GroupID, uint3 thread : SV_GroupThreadID)
{
	const uint frame = group.x;
	if (frame >= FrameCount) { return; } // (グループの全部が同じ列なので、まとめて抜ける)
	const uint t = thread.x;
	const int start = FirstSample + (int)(frame * Hop);

	// 窓をかけて、ビットを逆にした位置に置く
	for (uint i = t; i < FftSize; i += THREADS) {
		const int at = start + (int)i;
		const float sample = (at >= 0 && at < (int)SampleCount) ? Samples[at] : 0.0;
		Data[reversebits(i) >> (32 - Log2Size)] = float2(sample * Window[i], 0.0);
	}
	GroupMemoryBarrierWithGroupSync();

	// 基数 2 の FFT (回転の向きは CPU と同じ e^(-2πi jk/N)。力だけを使うので向きは結果に効かない)
	for (uint len = 2; len <= FftSize; len <<= 1) {
		const uint halfLen = len >> 1;
		for (uint k = t; k < FftSize / 2; k += THREADS) {
			const uint j = k & (halfLen - 1);
			const uint a = (k / halfLen) * len + j;
			const uint b = a + halfLen;
			float s, c;
			sincos(-6.283185307179586 * (float)j / (float)len, s, c);
			const float2 x = Data[b];
			const float2 w = float2(x.x * c - x.y * s, x.x * s + x.y * c);
			const float2 y = Data[a];
			Data[a] = y + w;
			Data[b] = y - w;
		}
		GroupMemoryBarrierWithGroupSync();
	}

	// 力 (絶対値の 2 乗)
	for (uint p = t; p <= FftSize / 2; p += THREADS) {
		const float2 v = Data[p];
		Data[p] = float2(dot(v, v), 0.0);
	}
	GroupMemoryBarrierWithGroupSync();

	// 段ごとの平均 (本が無い細い段は、真ん中の位置で前後の本から補う) を dB に
	const int lastBin = (int)(FftSize / 2);
	for (uint r = t; r < Rows; r += THREADS) {
		const float4 band = Bands[r];
		const int first = (int)band.x;
		const int last = (int)band.y;
		float value = 0.0;
		if (last >= first) {
			for (int i = first; i <= last; ++i) { value += Data[i].x; }
			value /= (float)(last - first + 1);
		}
		else {
			const int i0 = clamp((int)floor(band.z), 0, lastBin);
			const int i1 = min(i0 + 1, lastBin);
			const float f = band.z - (float)i0;
			value = Data[i0].x * (1.0 - f) + Data[i1].x * f;
		}
		Output[frame * Rows + r] = 10.0 * log10(value + 1e-12);
	}
}
