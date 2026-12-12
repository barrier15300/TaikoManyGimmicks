// 3D のモデル (FBX: .fbx) を読む。third_party/ufbx で読んで、Model::Data の形 (glTF と同じ向き・長さ) に直す
//
// 向き・長さ: ufbx に、y が上・z が手前 (右手系)・長さ 1 が 1 m に直させる (ノード・頂点・アニメーションとも)。
//   FBX のノードの決まり (ピボット・回転の前後の回転・メッシュだけに掛ける変換・親の大きさを受け継がないなど) も、
//   ufbx に普通の親子 (位置・回転・大きさ) に直させる。
// メッシュ: 多角形を三角形に分けて、材質ごとに 1 つの Primitive にする (中身が同じ角はまとめる)。
//   uv は上下を逆にする (FBX は下が 0)。頂点の色は使わない (FBX では、色として使うとは限らない)。
// スキン: メッシュの初めのスキンだけ。ウェイトは大きい順に 4 つまで。
// アニメーション: アニメーションのスタックごとに 1 つ。FBX の曲線 (オイラー角・いろいろな補間) を、ufbx で一定の間隔の値に焼いて (bake)、線形で補間する。
// 材質: 色 (base_color × base_factor。画像があれば、色の代わりに画像 × base_factor)・不透明度・画像 (埋め込みのものか、ファイルの横のファイル)。
//   FBX には両面・透明の扱いの決まりが無いので: 両面で描く。不透明度が 1 未満なら半透明。
//   画像に透明なところがあれば、濃さが 0 と 255 だけならマスク、半端な濃さがあれば半透明。
#include "Sdl/ModelData.h"
#include "Sdl/Internal.h"

#include "ufbx/ufbx.h"

#include <algorithm>
#include <map>

namespace tmg {

namespace {

using Data = Model::Data;
using Vec2 = Data::Vec2;
using Vec3 = Data::Vec3;
using Vec4 = Data::Vec4;

std::string Text(const ufbx_string& s) { return std::string(s.data, s.length); }

std::string ErrorText(const ufbx_error& error) {
	std::string text = Text(error.description);
	if (error.info_length > 0) { text += ": " + std::string(error.info, error.info_length); }
	return text;
}

// ufbx の行列 (3 行 4 列) を Matrix4 にする
Matrix4 FromUfbx(const ufbx_matrix& m) {
	Matrix4 r;
	r.m = { (float)m.m00, (float)m.m01, (float)m.m02, (float)m.m03,
		(float)m.m10, (float)m.m11, (float)m.m12, (float)m.m13,
		(float)m.m20, (float)m.m21, (float)m.m22, (float)m.m23,
		0, 0, 0, 1 };
	return r;
}

// 三角形の角 1 つ。ufbx_generate_indices がバイトで比べてまとめるので、隙間の無い形にする
class Corner {
public:
	Vec3 position{}, normal{};
	Vec2 uv{};
	std::array<std::uint16_t, 4> joints{};
	Vec4 weights{};
};
static_assert(sizeof(Corner) == sizeof(float) * 14);

// 材質の画像を読む: 埋め込みのもの → FBX のファイルからの相対の場所 → FBX のファイルと同じフォルダの、同じ名前のファイル
bool ReadTexture(const ufbx_texture& texture, const std::string& modelPath, std::vector<std::uint8_t>& rgba, int& width, int& height) {
	if (texture.content.size > 0 && texture.content.data != nullptr) { return Data::DecodeImage(std::span(static_cast<const unsigned char*>(texture.content.data), texture.content.size), rgba, width, height); }
	std::string relative = Text(texture.relative_filename);
	std::replace(relative.begin(), relative.end(), '\\', '/');
	const bool absolute = relative.starts_with('/') || (relative.size() >= 2 && relative[1] == ':');
	if (!relative.empty() && !absolute && Data::ReadImageFile(modelPath, relative, rgba, width, height)) { return true; }
	std::string name = !relative.empty() ? relative : Text(texture.absolute_filename);
	std::replace(name.begin(), name.end(), '\\', '/');
	name = name.substr(name.find_last_of('/') + 1);
	return !name.empty() && name != relative && Data::ReadImageFile(modelPath, name, rgba, width, height);
}

Data::Sampler VectorSampler(const ufbx_baked_vec3_list& keys) {
	Data::Sampler sampler;
	sampler.components = 3;
	for (const ufbx_baked_vec3& key : keys) {
		sampler.times.push_back((float)key.time);
		sampler.values.insert(sampler.values.end(), { (float)key.value.x, (float)key.value.y, (float)key.value.z });
	}
	return sampler;
}

Data::Sampler RotationSampler(const ufbx_baked_quat_list& keys) {
	Data::Sampler sampler;
	sampler.components = 4;
	for (const ufbx_baked_quat& key : keys) {
		sampler.times.push_back((float)key.time);
		sampler.values.insert(sampler.values.end(), { (float)key.value.x, (float)key.value.y, (float)key.value.z, (float)key.value.w });
	}
	return sampler;
}

} // namespace

bool Model::Data::LoadFbx(const std::string& path, std::string& error) {
	std::vector<unsigned char> file;
	if (!sdl::ReadWholeFile(sdl::ResolvePath(path), file)) {
		error = "file not found";
		return false;
	}
	ufbx_load_opts options{};
	options.file_format = UFBX_FILE_FORMAT_FBX;
	options.target_axes.right = UFBX_COORDINATE_AXIS_POSITIVE_X;
	options.target_axes.up = UFBX_COORDINATE_AXIS_POSITIVE_Y;
	options.target_axes.front = UFBX_COORDINATE_AXIS_POSITIVE_Z;
	options.target_unit_meters = 1;
	options.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
	options.geometry_transform_handling = UFBX_GEOMETRY_TRANSFORM_HANDLING_MODIFY_GEOMETRY;
	options.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_COMPENSATE;
	options.generate_missing_normals = true;
	options.clean_skin_weights = true;
	ufbx_error loadError{};
	const std::unique_ptr<ufbx_scene, decltype(&ufbx_free_scene)> loaded(ufbx_load_memory(file.data(), file.size(), &options, &loadError), ufbx_free_scene);
	if (loaded == nullptr) {
		error = ErrorText(loadError);
		return false;
	}
	const ufbx_scene& scene = *loaded;

	// 材質 (画像は、同じものを 1 回だけ読む)
	std::map<const ufbx_texture*, std::pair<std::vector<std::uint8_t>, std::array<int, 2>>> decoded; // 画像 → RGBA と大きさ
	for (const ufbx_material* source : scene.materials) {
		Material material;
		const ufbx_material_map& base = source->pbr.base_color;
		const ufbx_texture* texture = base.texture != nullptr ? base.texture : source->fbx.diffuse_color.texture;
		if (texture != nullptr && texture->file_textures.count > 0) { texture = texture->file_textures.data[0]; } // (重ねた画像は、いちばん下のもの)
		// (FBX では、色に画像をつなぐと、色の値は使わない)
		const float factor = source->pbr.base_factor.has_value ? (float)source->pbr.base_factor.value_real : 1.f;
		for (size_t k = 0; k < 3; ++k) { material.color[k] = std::clamp((texture != nullptr ? 1.f : (float)base.value_vec3.v[k]) * factor, 0.f, 1.f); }
		material.color[3] = source->pbr.opacity.has_value ? std::clamp((float)source->pbr.opacity.value_real, 0.f, 1.f) : 1.f;
		material.alpha = material.color[3] < 1 ? Material::Alpha::Blend : Material::Alpha::Opaque;
		material.doubleSided = true;
		material.unlit = source->features.unlit.enabled;
		if (texture != nullptr) {
			auto found = decoded.find(texture);
			if (found == decoded.end()) {
				std::vector<std::uint8_t> rgba;
				int width = 0, height = 0;
				if (!ReadTexture(*texture, path, rgba, width, height)) { sdl::Log("model: cannot read texture \"" + Text(texture->relative_filename) + "\" of " + path); }
				found = decoded.emplace(texture, std::make_pair(std::move(rgba), std::array<int, 2>{ width, height })).first;
			}
			const std::vector<std::uint8_t>& rgba = found->second.first;
			bool transparent = false, partial = false;
			for (size_t p = 3; p < rgba.size(); p += 4) {
				transparent = transparent || rgba[p] < 255;
				partial = partial || (rgba[p] > 0 && rgba[p] < 255);
			}
			if (transparent && material.alpha == Material::Alpha::Opaque) { material.alpha = partial ? Material::Alpha::Blend : Material::Alpha::Mask; }
			material.SetImage(rgba, found->second.second[0], found->second.second[1], 0.5f);
			material.repeat = texture->wrap_u != UFBX_WRAP_CLAMP || texture->wrap_v != UFBX_WRAP_CLAMP;
		}
		materials.push_back(std::move(material));
	}

	// メッシュ (材質ごとに分けて、三角形にする)
	for (const ufbx_mesh* mesh : scene.meshes) {
		std::vector<Primitive> primitives;
		const ufbx_skin_deformer* skin = mesh->skin_deformers.count > 0 ? mesh->skin_deformers.data[0] : nullptr;
		std::vector<std::uint32_t> triangle(mesh->max_face_triangles * 3);
		for (const ufbx_mesh_part& part : mesh->material_parts) {
			std::vector<Corner> corners;
			corners.reserve(part.num_triangles * 3);
			for (const std::uint32_t face : part.face_indices) {
				if (face < mesh->face_hole.count && mesh->face_hole.data[face]) { continue; }
				const std::uint32_t count = ufbx_triangulate_face(triangle.data(), triangle.size(), mesh, mesh->faces.data[face]);
				for (std::uint32_t k = 0; k < count * 3; ++k) {
					const std::uint32_t index = triangle[k];
					Corner corner;
					const ufbx_vec3 position = ufbx_get_vertex_vec3(&mesh->vertex_position, index);
					corner.position = { (float)position.x, (float)position.y, (float)position.z };
					if (mesh->vertex_normal.exists) {
						const ufbx_vec3 normal = ufbx_get_vertex_vec3(&mesh->vertex_normal, index);
						corner.normal = { (float)normal.x, (float)normal.y, (float)normal.z };
					}
					if (mesh->vertex_uv.exists) {
						const ufbx_vec2 uv = ufbx_get_vertex_vec2(&mesh->vertex_uv, index);
						corner.uv = { (float)uv.x, 1 - (float)uv.y };
					}
					const std::uint32_t vertex = mesh->vertex_indices.data[index];
					if (skin != nullptr && vertex < skin->vertices.count) {
						const ufbx_skin_vertex& weights = skin->vertices.data[vertex];
						for (std::uint32_t w = 0; w < std::min<std::uint32_t>(weights.num_weights, 4); ++w) {
							const ufbx_skin_weight& weight = skin->weights.data[weights.weight_begin + w];
							corner.joints[w] = (std::uint16_t)std::min<std::uint32_t>(weight.cluster_index, 0xFFFF);
							corner.weights[w] = (float)weight.weight;
						}
					}
					corners.push_back(corner);
				}
			}
			if (corners.empty()) { continue; }
			Primitive out;
			out.indices.resize(corners.size());
			const ufbx_vertex_stream stream{ corners.data(), corners.size(), sizeof(Corner) };
			ufbx_error indexError{};
			const size_t unique = ufbx_generate_indices(&stream, 1, out.indices.data(), out.indices.size(), nullptr, &indexError);
			if (indexError.type != UFBX_ERROR_NONE) { continue; }
			for (size_t i = 0; i < unique; ++i) {
				out.positions.push_back(corners[i].position);
				out.normals.push_back(corners[i].normal);
				if (mesh->vertex_uv.exists) { out.uvs.push_back(corners[i].uv); }
				if (skin != nullptr) {
					out.joints.push_back(corners[i].joints);
					out.weights.push_back(corners[i].weights);
				}
			}
			const ufbx_material* material = part.index < mesh->materials.count ? mesh->materials.data[part.index] : nullptr;
			out.material = material != nullptr ? (int)material->typed_id : -1;
			primitives.push_back(std::move(out));
		}
		meshes.push_back(std::move(primitives));
	}

	// ノード (ufbx が作る根のノードも含む。FBX の「見えない」ノードは描かない)
	nodes.resize(scene.nodes.count);
	for (size_t i = 0; i < scene.nodes.count; ++i) {
		const ufbx_node& source = *scene.nodes.data[i];
		Node& node = nodes[i];
		node.name = Text(source.name);
		node.parent = source.parent != nullptr ? (int)source.parent->typed_id : -1;
		node.mesh = source.mesh != nullptr ? (int)source.mesh->typed_id : -1;
		node.skin = source.mesh != nullptr && source.mesh->skin_deformers.count > 0 ? (int)source.mesh->skin_deformers.data[0]->typed_id : -1;
		const ufbx_transform& t = source.local_transform;
		node.translation = { (float)t.translation.x, (float)t.translation.y, (float)t.translation.z };
		node.rotation = { (float)t.rotation.x, (float)t.rotation.y, (float)t.rotation.z, (float)t.rotation.w };
		node.scale = { (float)t.scale.x, (float)t.scale.y, (float)t.scale.z };
	}
	SortNodes(std::vector<bool>(nodes.size(), true));
	for (size_t i = 0; i < nodes.size(); ++i) { nodes[i].visible = nodes[i].visible && scene.nodes.data[i]->visible; }

	// スキン (クラスターごとに 1 つのボーン)
	for (const ufbx_skin_deformer* source : scene.skin_deformers) {
		Skin skin;
		for (const ufbx_skin_cluster* cluster : source->clusters) {
			const bool valid = cluster->bone_node != nullptr;
			skin.joints.push_back(valid ? (int)cluster->bone_node->typed_id : 0);
			skin.inverseBind.push_back(valid ? FromUfbx(cluster->geometry_to_bone) : Matrix4());
			const std::string& name = nodes[(size_t)skin.joints.back()].name;
			if (valid && std::find(boneNames.begin(), boneNames.end(), name) == boneNames.end()) { boneNames.push_back(name); }
		}
		skins.push_back(std::move(skin));
	}

	// アニメーション (スタックごとに、初めを 0 秒にして焼く)
	for (const ufbx_anim_stack* stack : scene.anim_stacks) {
		ufbx_bake_opts bake{};
		bake.trim_start_time = true;
		bake.key_reduction_enabled = true;
		bake.key_reduction_rotation = true;
		ufbx_error bakeError{};
		const std::unique_ptr<ufbx_baked_anim, decltype(&ufbx_free_baked_anim)> baked(ufbx_bake_anim(&scene, stack->anim, &bake, &bakeError), ufbx_free_baked_anim);
		Animation animation;
		if (baked != nullptr) {
			for (const ufbx_baked_node& from : baked->nodes) {
				if (from.typed_id >= nodes.size()) { continue; }
				auto add = [&](Sampler sampler, Channel::Path path) {
					if (sampler.times.empty()) { return; }
					animation.length = std::max(animation.length, sampler.times.back());
					Channel channel;
					channel.node = (int)from.typed_id;
					channel.path = path;
					channel.sampler = (int)animation.samplers.size();
					animation.samplers.push_back(std::move(sampler));
					animation.channels.push_back(channel);
				};
				add(VectorSampler(from.translation_keys), Channel::Path::Translation);
				add(RotationSampler(from.rotation_keys), Channel::Path::Rotation);
				add(VectorSampler(from.scale_keys), Channel::Path::Scale);
			}
			animation.length = std::max(animation.length, (float)baked->playback_duration);
		}
		else { sdl::Log("model: cannot read animation \"" + Text(stack->name) + "\" of " + path + ": " + ErrorText(bakeError)); }
		animations.push_back(std::move(animation));
		animationNames.push_back(Text(stack->name));
	}
	return true;
}

} // namespace tmg
