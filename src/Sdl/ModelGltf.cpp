// 3D のモデル (glTF 2.0: .glb・.gltf と、glTF でできている .vrm) を読む。third_party/cgltf.h で読んで、Model::Data の形に直す
#include "Sdl/ModelData.h"
#include "Sdl/Internal.h"

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#include "cgltf.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <map>

namespace tmg {

namespace {

using Data = Model::Data;
using Vec3 = Data::Vec3;

// glTF の行列 (列ごとの 16 個) を Matrix4 (行ごと) にする
Matrix4 FromColumnMajor(const float* values) {
	Matrix4 m;
	for (size_t row = 0; row < 4; ++row) {
		for (size_t column = 0; column < 4; ++column) { m.m[row * 4 + column] = values[column * 4 + row]; }
	}
	return m;
}

cgltf_result ReadCallback(const cgltf_memory_options*, const cgltf_file_options*, const char* path, cgltf_size* size, void** data) {
	std::vector<unsigned char> bytes;
	if (!sdl::ReadWholeFile(sdl::ResolvePath(path), bytes)) { return cgltf_result_file_not_found; }
	void* memory = std::malloc(std::max<size_t>(bytes.size(), 1));
	if (memory == nullptr) { return cgltf_result_out_of_memory; }
	if (!bytes.empty()) { std::memcpy(memory, bytes.data(), bytes.size()); }
	*size = bytes.size();
	*data = memory;
	return cgltf_result_success;
}

void ReleaseCallback(const cgltf_memory_options*, const cgltf_file_options*, void* data) { std::free(data); }

std::string ResultText(cgltf_result result) {
	switch (result) {
	case cgltf_result_data_too_short: return "data too short";
	case cgltf_result_unknown_format: return "unknown format";
	case cgltf_result_invalid_json: return "invalid JSON";
	case cgltf_result_invalid_gltf: return "invalid glTF";
	case cgltf_result_file_not_found: return "file not found";
	case cgltf_result_io_error: return "I/O error";
	case cgltf_result_out_of_memory: return "out of memory";
	case cgltf_result_legacy_gltf: return "glTF 1.0 is not supported";
	default: return "error " + std::to_string((int)result);
	}
}

// アクセサの値を float にして並べる (components に 1 つの値の数)
std::vector<float> Unpack(const cgltf_accessor* accessor, size_t& components) {
	std::vector<float> out;
	components = accessor != nullptr ? cgltf_num_components(accessor->type) : 0;
	if (accessor == nullptr || components == 0) { return out; }
	out.resize(accessor->count * components);
	if (cgltf_accessor_unpack_floats(accessor, out.data(), out.size()) != out.size()) { out.clear(); }
	return out;
}

// glTF の画像を RGBA にする。読めなければ false
bool DecodeGltfImage(const cgltf_image& image, const std::string& modelPath, std::vector<std::uint8_t>& rgba, int& width, int& height) {
	if (image.buffer_view != nullptr) {
		const std::uint8_t* data = cgltf_buffer_view_data(image.buffer_view);
		return data != nullptr && Data::DecodeImage(std::span(data, image.buffer_view->size), rgba, width, height);
	}
	if (image.uri == nullptr) { return false; }
	const std::string_view address = image.uri;
	if (address.starts_with("data:")) {
		const size_t comma = address.find(',');
		if (comma == std::string_view::npos || comma < 7 || address.substr(comma - 7, 7) != ";base64") { return false; }
		const std::string_view payload = address.substr(comma + 1);
		const size_t padding = payload.size() >= 2 && payload.ends_with('=') ? (payload.ends_with("==") ? 2 : 1) : 0;
		if (payload.size() / 4 * 3 < padding) { return false; }
		const size_t size = payload.size() / 4 * 3 - padding;
		cgltf_options options{};
		void* decoded = nullptr; // (cgltf が malloc で作る)
		const bool ok = cgltf_load_buffer_base64(&options, size, payload.data(), &decoded) == cgltf_result_success &&
			Data::DecodeImage(std::span(static_cast<const unsigned char*>(decoded), size), rgba, width, height);
		std::free(decoded);
		return ok;
	}
	std::string uri = image.uri;
	uri.resize(cgltf_decode_uri(uri.data()));
	return Data::ReadImageFile(modelPath, uri, rgba, width, height);
}

// 三角形の列・扇を、三角形ごとの 3 つの番号にする
std::vector<std::uint32_t> Triangles(cgltf_primitive_type type, const std::vector<std::uint32_t>& indices) {
	if (type == cgltf_primitive_type_triangles) { return std::vector<std::uint32_t>(indices.begin(), indices.begin() + (std::ptrdiff_t)(indices.size() / 3 * 3)); }
	std::vector<std::uint32_t> out;
	for (size_t i = 2; i < indices.size(); ++i) {
		if (type == cgltf_primitive_type_triangle_strip) {
			if (i % 2 == 0) { out.insert(out.end(), { indices[i - 2], indices[i - 1], indices[i] }); }
			else { out.insert(out.end(), { indices[i - 1], indices[i - 2], indices[i] }); }
		}
		else { out.insert(out.end(), { indices[0], indices[i - 1], indices[i] }); }
	}
	return out;
}

// 法線が無いときに、面の向きから作る (頂点を共有する面の平均)
std::vector<Vec3> ComputeNormals(const std::vector<Vec3>& positions, const std::vector<std::uint32_t>& indices) {
	std::vector<Vec3> normals(positions.size(), Vec3{ 0, 0, 0 });
	for (size_t i = 0; i + 2 < indices.size(); i += 3) {
		const Vec3& a = positions[indices[i]];
		const Vec3& b = positions[indices[i + 1]];
		const Vec3& c = positions[indices[i + 2]];
		const Vec3 u{ b[0] - a[0], b[1] - a[1], b[2] - a[2] }, v{ c[0] - a[0], c[1] - a[1], c[2] - a[2] };
		const Vec3 n{ u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0] };
		for (size_t k = 0; k < 3; ++k) {
			Vec3& target = normals[indices[i + k]];
			for (size_t j = 0; j < 3; ++j) { target[j] += n[j]; }
		}
	}
	return normals;
}

} // namespace

bool Model::Data::LoadGltf(const std::string& path, std::string& error) {
	cgltf_options options{};
	options.file.read = ReadCallback;
	options.file.release = ReleaseCallback;
	cgltf_data* gltf = nullptr;
	cgltf_result result = cgltf_parse_file(&options, path.c_str(), &gltf);
	if (result == cgltf_result_success) { result = cgltf_load_buffers(&options, gltf, path.c_str()); }
	if (result == cgltf_result_success) { result = cgltf_validate(gltf); }
	if (result != cgltf_result_success) {
		error = ResultText(result);
		if (gltf != nullptr) { cgltf_free(gltf); }
		return false;
	}

	// 材質 (画像は、使う形 (透明の扱い・しきい値) ごとに作る)
	std::map<size_t, std::pair<std::vector<std::uint8_t>, std::array<int, 2>>> decoded; // 画像の番号 → RGBA と大きさ
	for (size_t i = 0; i < gltf->materials_count; ++i) {
		const cgltf_material& source = gltf->materials[i];
		Material material;
		const cgltf_texture_view* view = nullptr;
		if (source.has_pbr_metallic_roughness) {
			std::copy(std::begin(source.pbr_metallic_roughness.base_color_factor), std::end(source.pbr_metallic_roughness.base_color_factor), material.color.begin());
			view = &source.pbr_metallic_roughness.base_color_texture;
		}
		material.alpha = source.alpha_mode == cgltf_alpha_mode_mask ? Material::Alpha::Mask : source.alpha_mode == cgltf_alpha_mode_blend ? Material::Alpha::Blend : Material::Alpha::Opaque;
		material.doubleSided = source.double_sided != 0;
		material.unlit = source.unlit != 0;
		const float cutoff = source.alpha_cutoff;
		const cgltf_texture* texture = view != nullptr ? view->texture : nullptr;
		const cgltf_image* image = texture != nullptr ? texture->image : nullptr;
		if (image != nullptr) {
			const size_t index = cgltf_image_index(gltf, image);
			auto found = decoded.find(index);
			if (found == decoded.end()) {
				std::vector<std::uint8_t> rgba;
				int width = 0, height = 0;
				if (!DecodeGltfImage(*image, path, rgba, width, height)) { sdl::Log("model: cannot read image " + std::to_string(index) + " of " + path); }
				found = decoded.emplace(index, std::make_pair(std::move(rgba), std::array<int, 2>{ width, height })).first;
			}
			material.SetImage(found->second.first, found->second.second[0], found->second.second[1], cutoff);
			if (texture->sampler != nullptr) {
				material.repeat = texture->sampler->wrap_s != cgltf_wrap_mode_clamp_to_edge || texture->sampler->wrap_t != cgltf_wrap_mode_clamp_to_edge;
			}
		}
		if (material.alpha == Material::Alpha::Mask) {
			material.hidden = !material.texture.IsValid() && material.color[3] < cutoff;
			material.color[3] = 1;
		}
		if (material.alpha == Material::Alpha::Opaque) { material.color[3] = 1; }
		materials.push_back(std::move(material));
	}

	// メッシュ
	for (size_t m = 0; m < gltf->meshes_count; ++m) {
		const cgltf_mesh& source = gltf->meshes[m];
		std::vector<Primitive> primitives;
		for (size_t p = 0; p < source.primitives_count; ++p) {
			const cgltf_primitive& prim = source.primitives[p];
			const bool triangles = prim.type == cgltf_primitive_type_triangles || prim.type == cgltf_primitive_type_triangle_strip || prim.type == cgltf_primitive_type_triangle_fan;
			if (!triangles || prim.has_draco_mesh_compression) { continue; } // (線・点と、Draco で縮めたものは描かない)
			Primitive out;
			size_t components = 0;
			const std::vector<float> positions = Unpack(cgltf_find_accessor(&prim, cgltf_attribute_type_position, 0), components);
			if (components != 3 || positions.empty()) { continue; }
			const size_t count = positions.size() / 3;
			out.positions.resize(count);
			for (size_t i = 0; i < count; ++i) { out.positions[i] = { positions[i * 3], positions[i * 3 + 1], positions[i * 3 + 2] }; }
			if (const std::vector<float> values = Unpack(cgltf_find_accessor(&prim, cgltf_attribute_type_normal, 0), components); components == 3 && values.size() == count * 3) {
				out.normals.resize(count);
				for (size_t i = 0; i < count; ++i) { out.normals[i] = { values[i * 3], values[i * 3 + 1], values[i * 3 + 2] }; }
			}
			// (uv は、材質の画像が使う組)
			const cgltf_int uvSet = prim.material != nullptr && prim.material->has_pbr_metallic_roughness ? prim.material->pbr_metallic_roughness.base_color_texture.texcoord : 0;
			if (const std::vector<float> values = Unpack(cgltf_find_accessor(&prim, cgltf_attribute_type_texcoord, uvSet), components); components == 2 && values.size() == count * 2) {
				out.uvs.resize(count);
				for (size_t i = 0; i < count; ++i) { out.uvs[i] = { values[i * 2], values[i * 2 + 1] }; }
			}
			if (const std::vector<float> values = Unpack(cgltf_find_accessor(&prim, cgltf_attribute_type_color, 0), components); (components == 3 || components == 4) && values.size() == count * components) {
				out.colors.resize(count);
				for (size_t i = 0; i < count; ++i) { out.colors[i] = { values[i * components], values[i * components + 1], values[i * components + 2], components == 4 ? values[i * components + 3] : 1.f }; }
			}
			const cgltf_accessor* jointsAccessor = cgltf_find_accessor(&prim, cgltf_attribute_type_joints, 0);
			const std::vector<float> weights = Unpack(cgltf_find_accessor(&prim, cgltf_attribute_type_weights, 0), components);
			if (jointsAccessor != nullptr && jointsAccessor->count == count && cgltf_num_components(jointsAccessor->type) == 4 && components == 4 && weights.size() == count * 4) {
				out.joints.resize(count);
				out.weights.resize(count);
				for (size_t i = 0; i < count; ++i) {
					cgltf_uint j[4] = { 0, 0, 0, 0 };
					cgltf_accessor_read_uint(jointsAccessor, i, j, 4);
					out.joints[i] = { (std::uint16_t)std::min<cgltf_uint>(j[0], 0xFFFF), (std::uint16_t)std::min<cgltf_uint>(j[1], 0xFFFF),
						(std::uint16_t)std::min<cgltf_uint>(j[2], 0xFFFF), (std::uint16_t)std::min<cgltf_uint>(j[3], 0xFFFF) };
					out.weights[i] = { weights[i * 4], weights[i * 4 + 1], weights[i * 4 + 2], weights[i * 4 + 3] };
				}
			}
			std::vector<std::uint32_t> indices;
			if (prim.indices != nullptr) {
				indices.resize(prim.indices->count);
				for (size_t i = 0; i < indices.size(); ++i) { indices[i] = (std::uint32_t)cgltf_accessor_read_index(prim.indices, i); }
			}
			else {
				indices.resize(count);
				for (size_t i = 0; i < count; ++i) { indices[i] = (std::uint32_t)i; }
			}
			std::erase_if(indices, [count](std::uint32_t index) { return index >= count; });
			out.indices = Triangles(prim.type, indices);
			if (out.normals.empty()) { out.normals = ComputeNormals(out.positions, out.indices); }
			out.material = prim.material != nullptr ? (int)cgltf_material_index(gltf, prim.material) : -1;
			primitives.push_back(std::move(out));
		}
		meshes.push_back(std::move(primitives));
	}

	// ノード
	nodes.resize(gltf->nodes_count);
	for (size_t i = 0; i < gltf->nodes_count; ++i) {
		const cgltf_node& source = gltf->nodes[i];
		Node& node = nodes[i];
		node.name = source.name != nullptr ? source.name : "";
		node.parent = source.parent != nullptr ? (int)cgltf_node_index(gltf, source.parent) : -1;
		node.mesh = source.mesh != nullptr ? (int)cgltf_mesh_index(gltf, source.mesh) : -1;
		node.skin = source.skin != nullptr ? (int)cgltf_skin_index(gltf, source.skin) : -1;
		node.hasMatrix = source.has_matrix != 0;
		if (node.hasMatrix) { node.matrix = FromColumnMajor(source.matrix); }
		if (source.has_translation) { std::copy(std::begin(source.translation), std::end(source.translation), node.translation.begin()); }
		if (source.has_rotation) { std::copy(std::begin(source.rotation), std::end(source.rotation), node.rotation.begin()); }
		if (source.has_scale) { std::copy(std::begin(source.scale), std::end(source.scale), node.scale.begin()); }
	}
	// 場面に出るノード (場面が無ければ、親の無いノードすべて)
	const cgltf_scene* scene = gltf->scene != nullptr ? gltf->scene : gltf->scenes_count > 0 ? &gltf->scenes[0] : nullptr;
	std::vector<bool> inScene(nodes.size(), scene == nullptr);
	for (size_t i = 0; scene != nullptr && i < scene->nodes_count; ++i) { inScene[cgltf_node_index(gltf, scene->nodes[i])] = true; }
	SortNodes(inScene);

	// スキン
	for (size_t i = 0; i < gltf->skins_count; ++i) {
		const cgltf_skin& source = gltf->skins[i];
		Skin skin;
		size_t components = 0;
		const std::vector<float> matrices = Unpack(source.inverse_bind_matrices, components);
		for (size_t j = 0; j < source.joints_count; ++j) {
			skin.joints.push_back((int)cgltf_node_index(gltf, source.joints[j]));
			skin.inverseBind.push_back(components == 16 && matrices.size() >= (j + 1) * 16 ? FromColumnMajor(&matrices[j * 16]) : Matrix4());
			const std::string& name = nodes[(size_t)skin.joints.back()].name;
			if (std::find(boneNames.begin(), boneNames.end(), name) == boneNames.end()) { boneNames.push_back(name); }
		}
		skins.push_back(std::move(skin));
	}

	// アニメーション
	for (size_t i = 0; i < gltf->animations_count; ++i) {
		const cgltf_animation& source = gltf->animations[i];
		Animation animation;
		for (size_t s = 0; s < source.samplers_count; ++s) {
			const cgltf_animation_sampler& from = source.samplers[s];
			Sampler sampler;
			sampler.interpolation = from.interpolation == cgltf_interpolation_type_step ? Sampler::Interpolation::Step :
				from.interpolation == cgltf_interpolation_type_cubic_spline ? Sampler::Interpolation::Cubic : Sampler::Interpolation::Linear;
			size_t components = 0;
			sampler.times = Unpack(from.input, components);
			sampler.values = Unpack(from.output, components);
			sampler.components = (int)components;
			if (!sampler.times.empty()) { animation.length = std::max(animation.length, sampler.times.back()); }
			animation.samplers.push_back(std::move(sampler));
		}
		for (size_t c = 0; c < source.channels_count; ++c) {
			const cgltf_animation_channel& from = source.channels[c];
			if (from.target_node == nullptr || from.sampler == nullptr) { continue; }
			Channel channel;
			channel.node = (int)cgltf_node_index(gltf, from.target_node);
			channel.sampler = (int)(from.sampler - source.samplers);
			if (from.target_path == cgltf_animation_path_type_translation) { channel.path = Channel::Path::Translation; }
			else if (from.target_path == cgltf_animation_path_type_rotation) { channel.path = Channel::Path::Rotation; }
			else if (from.target_path == cgltf_animation_path_type_scale) { channel.path = Channel::Path::Scale; }
			else { continue; } // (モーフの重みは使わない)
			const int needed = channel.path == Channel::Path::Rotation ? 4 : 3;
			if (animation.samplers[(size_t)channel.sampler].components != needed) { continue; }
			animation.channels.push_back(channel);
		}
		animations.push_back(std::move(animation));
		animationNames.push_back(source.name != nullptr ? source.name : "");
	}
	cgltf_free(gltf);
	return true;
}

} // namespace tmg
