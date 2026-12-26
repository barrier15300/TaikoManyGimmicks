#include "Util/FileIo.h"

namespace tmg {

FileIo::File FileIo::OpenRead(const std::filesystem::path& path) {
#ifdef _WIN32
	File file(_wfopen(path.c_str(), L"rb"));
#else
	File file(std::fopen(path.c_str(), "rb"));
#endif
	if (file) { std::setvbuf(file.get(), nullptr, _IONBF, 0); }
	return file;
}

std::optional<std::string> FileIo::ReadFileBytes(const std::filesystem::path& path) {
	const File in = OpenRead(path);
	std::error_code error;
	const std::uintmax_t size = in ? std::filesystem::file_size(path, error) : 0;
	if (!in || error) { return std::nullopt; }
	std::string bytes((size_t)size, 0);
	// (開けても、途中で読めなくなることがある (ネットワークのドライブなど)。途中までの中身を、ファイルの全部として返さない:
	//  譜面エディターがそれを開いて保存すると、元のファイルを短い中身で上書きしてしまう)
	if (std::fread(bytes.data(), 1, bytes.size(), in.get()) != bytes.size()) { return std::nullopt; }
	return bytes;
}

std::optional<FileIo::Stamp> FileIo::StampOf(const std::filesystem::path& path) {
	std::error_code sizeError, timeError;
	const Stamp stamp{ std::filesystem::file_size(path, sizeError), std::filesystem::last_write_time(path, timeError) };
	return sizeError || timeError ? std::nullopt : std::optional(stamp);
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
