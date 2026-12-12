// 3D のモデルを描く (読むのは ModelGltf.cpp・ModelFbx.cpp)
//
// 描くたびに: アニメーションの時刻の位置・回転・大きさ → 姿勢の上書き → ノードの行列 (親から順に) → 頂点 (スキンならボーンの行列をウェイトで混ぜる)
// → 画面の向きに直して gfx::DrawMesh。
#include "Sdl/ModelData.h"
#include "Sdl/Internal.h"

#include "stb_image.h"

#include <algorithm>
#include <cmath>

namespace tmg {

namespace {

using Data = Model::Data;
using Vec3 = Data::Vec3;
using Vec4 = Data::Vec4;
using Primitive = Data::Primitive;
using Material = Data::Material;
using Node = Data::Node;
using Skin = Data::Skin;
using Sampler = Data::Sampler;
using Channel = Data::Channel;
using Animation = Data::Animation;
using DrawItem = Data::DrawItem;

Matrix4 Compose(const Vec3& t, const Vec4& r, const Vec3& s) {
	return Matrix4::Translate(t[0], t[1], t[2]) * Matrix4::Rotate(r[0], r[1], r[2], r[3]) * Matrix4::Scale(s[0], s[1], s[2]);
}

// 四元数の球面線形補間
Vec4 Slerp(Vec4 a, Vec4 b, float t) {
	float dot = a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3];
	if (dot < 0) {
		for (float& v : b) { v = -v; }
		dot = -dot;
	}
	Vec4 out{};
	if (dot > 0.9995f) {
		for (size_t i = 0; i < 4; ++i) { out[i] = a[i] + (b[i] - a[i]) * t; }
	}
	else {
		const float angle = std::acos(std::clamp(dot, -1.f, 1.f)), s = std::sin(angle);
		const float wa = std::sin((1 - t) * angle) / s, wb = std::sin(t * angle) / s;
		for (size_t i = 0; i < 4; ++i) { out[i] = a[i] * wa + b[i] * wb; }
	}
	const float length = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
	if (length > 0) {
		for (float& v : out) { v /= length; }
	}
	return out;
}

// 時刻 t の値を out (components 個) に書く
void Sample(const Sampler& s, float t, float* out, bool rotation) {
	const size_t count = s.times.size();
	const size_t c = (size_t)s.components;
	const bool cubic = s.interpolation == Sampler::Interpolation::Cubic;
	if (count == 0 || s.values.size() < count * c * (cubic ? 3 : 1)) { return; }
	auto value = [&](size_t key) { return s.values.data() + (cubic ? (key * 3 + 1) * c : key * c); };
	if (count == 1 || t <= s.times.front()) {
		std::copy(value(0), value(0) + c, out);
		return;
	}
	if (t >= s.times.back()) {
		std::copy(value(count - 1), value(count - 1) + c, out);
		return;
	}
	const size_t k = (size_t)(std::upper_bound(s.times.begin(), s.times.end(), t) - s.times.begin()) - 1;
	const float t0 = s.times[k], t1 = s.times[k + 1], dt = t1 - t0;
	const float u = dt > 0 ? (t - t0) / dt : 0;
	const float* a = value(k);
	const float* b = value(k + 1);
	switch (s.interpolation) {
	case Sampler::Interpolation::Step:
		std::copy(a, a + c, out);
		return;
	case Sampler::Interpolation::Linear:
		if (rotation && c == 4) {
			const Vec4 q = Slerp({ a[0], a[1], a[2], a[3] }, { b[0], b[1], b[2], b[3] }, u);
			std::copy(q.begin(), q.end(), out);
			return;
		}
		for (size_t i = 0; i < c; ++i) { out[i] = a[i] + (b[i] - a[i]) * u; }
		return;
	case Sampler::Interpolation::Cubic: {
		const float* outTangent = s.values.data() + (k * 3 + 2) * c;
		const float* inTangent = s.values.data() + ((k + 1) * 3) * c;
		const float u2 = u * u, u3 = u2 * u;
		const float h00 = 2 * u3 - 3 * u2 + 1, h10 = u3 - 2 * u2 + u, h01 = -2 * u3 + 3 * u2, h11 = u3 - u2;
		for (size_t i = 0; i < c; ++i) { out[i] = h00 * a[i] + h10 * dt * outTangent[i] + h01 * b[i] + h11 * dt * inTangent[i]; }
		if (rotation && c == 4) {
			const float length = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2] + out[3] * out[3]);
			for (size_t i = 0; length > 0 && i < 4; ++i) { out[i] /= length; }
		}
		return;
	}
	}
}

} // namespace

// ---- 読む (ファイルの形によらないところ) ----

void Model::Data::Material::SetImage(std::vector<std::uint8_t> rgba, int width, int height, float cutoff) {
	if (rgba.empty()) { return; }
	if (alpha == Alpha::Mask) {
		// (しきい値で、不透明か透明かに分ける)
		const float threshold = color[3] > 0 ? cutoff / color[3] * 255 : 256;
		for (size_t p = 3; p < rgba.size(); p += 4) { rgba[p] = rgba[p] >= threshold ? 255 : 0; }
	}
	texture = Texture::FromPixels(width, height, rgba, alpha != Alpha::Opaque);
}

bool Model::Data::DecodeImage(std::span<const unsigned char> bytes, std::vector<std::uint8_t>& rgba, int& width, int& height) {
	if (bytes.empty() || bytes.data() == nullptr || bytes.size() > (size_t)INT32_MAX) { return false; }
	int components = 0;
	const std::unique_ptr<unsigned char, void (*)(void*)> pixels(stbi_load_from_memory(bytes.data(), (int)bytes.size(), &width, &height, &components, 4), &stbi_image_free);
	if (pixels == nullptr) { return false; }
	const std::span<const unsigned char> decoded(pixels.get(), (size_t)width * height * 4);
	rgba.assign(decoded.begin(), decoded.end());
	return true;
}

bool Model::Data::ReadImageFile(const std::string& modelPath, const std::string& relative, std::vector<std::uint8_t>& rgba, int& width, int& height) {
	const size_t slash = modelPath.find_last_of("/\\");
	const std::string path = (slash == std::string::npos ? std::string() : modelPath.substr(0, slash + 1)) + relative;
	std::vector<unsigned char> file;
	return sdl::ReadWholeFile(sdl::ResolvePath(path), file) && DecodeImage(file, rgba, width, height);
}

void Model::Data::SortNodes(const std::vector<bool>& inScene) {
	std::vector<std::vector<int>> children(nodes.size());
	for (size_t i = 0; i < nodes.size(); ++i) {
		if (nodes[i].parent >= 0) { children[(size_t)nodes[i].parent].push_back((int)i); }
	}
	order.clear();
	auto visit = [&](auto&& self, int node, bool visible) -> void {
		order.push_back(node);
		nodes[(size_t)node].visible = visible;
		for (const int child : children[(size_t)node]) { self(self, child, visible); }
	};
	for (size_t i = 0; i < nodes.size(); ++i) {
		if (nodes[i].parent < 0) { visit(visit, (int)i, i < inScene.size() && inScene[i]); }
	}
}

Model::Model() : data_(std::make_unique<Data>()) {}
Model::~Model() = default;

std::shared_ptr<Model> Model::Load(const std::string& path, std::string& error) {
	// (形は拡張子で決める。.fbx 以外は glTF として読む)
	std::string extension = path.substr(std::min(path.size(), path.find_last_of('.')));
	std::transform(extension.begin(), extension.end(), extension.begin(), [](char c) { return (char)std::tolower((unsigned char)c); });
	auto model = std::make_shared<Model>();
	const bool loaded = extension == ".fbx" ? model->data_->LoadFbx(path, error) : model->data_->LoadGltf(path, error);
	return loaded ? model : nullptr;
}

const std::vector<std::string>& Model::Animations() const { return data_->animationNames; }

const std::vector<std::string>& Model::Bones() const { return data_->boneNames; }

double Model::AnimationLength(int index) const {
	return index >= 0 && index < (int)data_->animations.size() ? data_->animations[(size_t)index].length : 0;
}

int Model::FindAnimation(std::string_view name) const {
	const auto& names = data_->animationNames;
	const auto found = std::find(names.begin(), names.end(), name);
	return found != names.end() ? (int)(found - names.begin()) : -1;
}

int Model::FindNode(std::string_view name) const {
	const auto& nodes = data_->nodes;
	const auto found = std::find_if(nodes.begin(), nodes.end(), [&](const Node& node) { return node.name == name; });
	return found != nodes.end() ? (int)(found - nodes.begin()) : -1;
}

int Model::NodeCount() const { return (int)data_->nodes.size(); }

void Model::Draw(const DrawOptions& o) {
	Data& d = *data_;
	const size_t count = d.nodes.size();
	// 位置・回転・大きさ (アニメーションの時刻のもの)
	d.translations.resize(count);
	d.rotations.resize(count);
	d.scales.resize(count);
	for (size_t i = 0; i < count; ++i) {
		d.translations[i] = d.nodes[i].translation;
		d.rotations[i] = d.nodes[i].rotation;
		d.scales[i] = d.nodes[i].scale;
	}
	if (o.animation >= 0 && o.animation < (int)d.animations.size()) {
		const Animation& animation = d.animations[(size_t)o.animation];
		double time = std::isfinite(o.time) ? o.time : 0;
		if (o.loop && animation.length > 0) {
			time = std::fmod(time, (double)animation.length);
			if (time < 0) { time += animation.length; }
		}
		else { time = std::clamp(time, 0.0, (double)animation.length); }
		for (const Channel& channel : animation.channels) {
			const Sampler& sampler = animation.samplers[(size_t)channel.sampler];
			const size_t node = (size_t)channel.node;
			float* out = channel.path == Channel::Path::Translation ? d.translations[node].data() : channel.path == Channel::Path::Rotation ? d.rotations[node].data() : d.scales[node].data();
			Sample(sampler, (float)time, out, channel.path == Channel::Path::Rotation);
		}
	}
	// ノードの行列 (親から順に)。姿勢の上書きは、画面の向きを glTF の向きに直して掛ける (x の軸で 180 度回したので、y・z の軸の回転とずれは逆向き)
	d.globals.assign(count, Matrix4());
	std::vector<const Pose*> poses(count, nullptr);
	for (const auto& [node, pose] : o.poses) {
		if (node >= 0 && node < (int)count) { poses[(size_t)node] = &pose; }
	}
	for (const int index : d.order) {
		const size_t i = (size_t)index;
		const Node& node = d.nodes[i];
		Matrix4 local = node.hasMatrix ? node.matrix : Compose(d.translations[i], d.rotations[i], d.scales[i]);
		if (const Pose* pose = poses[i]) {
			const Matrix4 rotate = Matrix4::RotateZ(-pose->rz) * Matrix4::RotateY(-pose->ry) * Matrix4::RotateX(pose->rx);
			const Matrix4 scale = Matrix4::Scale(pose->scale, pose->scale, pose->scale);
			if (node.hasMatrix) { local = Matrix4::Translate(pose->x, -pose->y, -pose->z) * node.matrix * rotate * scale; }
			else {
				const Vec3& t = d.translations[i];
				local = Matrix4::Translate(t[0] + pose->x, t[1] - pose->y, t[2] - pose->z) * Matrix4::Rotate(d.rotations[i][0], d.rotations[i][1], d.rotations[i][2], d.rotations[i][3]) *
					rotate * Matrix4::Scale(d.scales[i][0] * pose->scale, d.scales[i][1] * pose->scale, d.scales[i][2] * pose->scale);
			}
		}
		d.globals[i] = node.parent >= 0 ? d.globals[(size_t)node.parent] * local : local;
	}

	// 頂点 (glTF の向き → 画面の向き: y・z を逆に)
	size_t total = 0;
	for (const int index : d.order) {
		const Node& node = d.nodes[(size_t)index];
		if (!node.visible || node.mesh < 0 || node.mesh >= (int)d.meshes.size()) { continue; }
		for (const Primitive& primitive : d.meshes[(size_t)node.mesh]) { total += primitive.positions.size(); }
	}
	d.vertices.resize(total);
	d.items.clear();
	size_t next = 0;
	for (const int index : d.order) {
		const Node& node = d.nodes[(size_t)index];
		if (!node.visible || node.mesh < 0 || node.mesh >= (int)d.meshes.size()) { continue; }
		const Skin* skin = node.skin >= 0 && node.skin < (int)d.skins.size() ? &d.skins[(size_t)node.skin] : nullptr;
		if (skin != nullptr) {
			d.joints.resize(skin->joints.size());
			for (size_t j = 0; j < skin->joints.size(); ++j) { d.joints[j] = d.globals[(size_t)skin->joints[j]] * skin->inverseBind[j]; }
		}
		const Matrix4& global = d.globals[(size_t)index];
		const Matrix4 normalMatrix = global.Inverse().Transposed();
		for (const Primitive& primitive : d.meshes[(size_t)node.mesh]) {
			const Material* material = primitive.material >= 0 && primitive.material < (int)d.materials.size() ? &d.materials[(size_t)primitive.material] : nullptr;
			const Vec4 color = material != nullptr ? material->color : Vec4{ 1, 1, 1, 1 };
			const bool skinned = skin != nullptr && !primitive.joints.empty();
			DrawItem item;
			item.first = next;
			item.count = primitive.positions.size();
			item.primitive = &primitive;
			item.material = material;
			for (size_t v = 0; v < primitive.positions.size(); ++v) {
				Matrix4 blended;
				const Matrix4* m = &global;
				const Matrix4* n = &normalMatrix;
				if (skinned) {
					// (ボーンの行列をウェイトで混ぜる。ウェイトが無ければノードの行列のまま)
					const auto& joints = primitive.joints[v];
					const Vec4& weights = primitive.weights[v];
					float sum = 0;
					blended.m.fill(0);
					for (size_t k = 0; k < 4; ++k) {
						if (weights[k] <= 0 || joints[k] >= d.joints.size()) { continue; }
						sum += weights[k];
						const Matrix4& joint = d.joints[joints[k]];
						for (size_t e = 0; e < 16; ++e) { blended.m[e] += joint.m[e] * weights[k]; }
					}
					if (sum > 0) {
						for (float& e : blended.m) { e /= sum; }
						m = &blended;
						n = &blended; // (ボーンの大きさが揃っていれば法線もこれでよい。長さはシェーダーで 1 にする)
					}
				}
				const Vec3& p = primitive.positions[v];
				const std::array<float, 4> position = m->Apply(p[0], p[1], p[2]);
				const Vec3& nv = primitive.normals[v];
				const std::array<float, 4> normal = n->Apply(nv[0], nv[1], nv[2], 0);
				gfx::MeshVertex& out = d.vertices[next++];
				out.x = position[0];
				out.y = -position[1];
				out.z = -position[2];
				out.nx = normal[0];
				out.ny = -normal[1];
				out.nz = -normal[2];
				if (!primitive.uvs.empty()) {
					out.u = primitive.uvs[v][0];
					out.v = primitive.uvs[v][1];
				}
				const Vec4 vertexColor = primitive.colors.empty() ? Vec4{ 1, 1, 1, 1 } : primitive.colors[v];
				out.r = color[0] * vertexColor[0];
				out.g = color[1] * vertexColor[1];
				out.b = color[2] * vertexColor[2];
				out.a = material != nullptr && material->alpha == Material::Alpha::Blend ? color[3] * vertexColor[3] : 1.f;
			}
			if (material == nullptr || !material->hidden) { d.items.push_back(item); }
		}
	}

	// 不透明なもの・マスクのものを先に、半透明のものを後に (半透明は奥行きを残さない)。全部を 1 つの 3D の場面に描く
	gfx::DrawInScene([&] { DrawItems(o); });
}

void Model::DrawItems(const DrawOptions& o) {
	const Data& d = *data_;
	for (const bool blendPass : { false, true }) {
		for (const DrawItem& item : d.items) {
			const bool blend = item.material != nullptr && item.material->alpha == Material::Alpha::Blend;
			if (blend != blendPass) { continue; }
			gfx::Mesh mesh;
			mesh.vertices = std::span<const gfx::MeshVertex>(d.vertices.data() + item.first, item.count);
			mesh.indices = item.primitive->indices;
			if (item.material != nullptr) {
				mesh.texture = item.material->texture;
				mesh.repeat = item.material->repeat;
			}
			mesh.model = o.transform;
			mesh.shader = o.shader;
			mesh.params = o.params;
			mesh.time = o.shaderTime;
			mesh.cull = item.material != nullptr && item.material->doubleSided ? gfx::Mesh::Cull::None : gfx::Mesh::Cull::Back;
			mesh.depthWrite = !blend;
			mesh.lit = o.lit && (item.material == nullptr || !item.material->unlit);
			gfx::DrawMesh(mesh);
		}
	}
}

} // namespace tmg
