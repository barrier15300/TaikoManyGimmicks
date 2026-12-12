#include "Util/FileIo.h"

namespace tmg {

std::optional<std::string> FileIo::ReadFileBytes(const std::filesystem::path& path) {
	std::ifstream in(path, std::ios::binary | std::ios::ate);
	if (!in) { return std::nullopt; }
	const std::streamoff size = in.tellg();
	if (size < 0) { return std::nullopt; }
	std::string bytes((size_t)size, 0);
	in.seekg(0);
	in.read(bytes.data(), (std::streamsize)size);
	// (開けても、途中で読めなくなることがある (ネットワークのドライブなど)。途中までの中身を、ファイルの全部として返さない:
	//  譜面エディターがそれを開いて保存すると、元のファイルを短い中身で上書きしてしまう)
	if (in.gcount() != (std::streamsize)size) { return std::nullopt; }
	return bytes;
}

bool FileIo::WriteFileAtomic(const std::filesystem::path& target, std::string_view bytes, const std::filesystem::path& temp) {
	bool written = false;
	{
		std::ofstream out(temp, std::ios::binary | std::ios::trunc);
		if (out) {
			out.write(bytes.data(), (std::streamsize)bytes.size());
			out.close();
			written = !out.fail();
		}
	}
	std::error_code error;
	if (written) {
		std::filesystem::rename(temp, target, error);
		if (!error) { return true; }
	}
	std::filesystem::remove(temp, error);
	return false;
}

bool FileIo::IsSafeRelative(const std::filesystem::path& path) {
	if (path.empty() || path.is_absolute() || path.has_root_name() || path.has_root_directory()) { return false; }
	for (const std::filesystem::path& part : path) {
		if (part == ".." || part == "." || part.empty()) { return false; }
		if (part.native().find(':') != std::filesystem::path::string_type::npos) { return false; }
	}
	return true;
}

} // namespace tmg
