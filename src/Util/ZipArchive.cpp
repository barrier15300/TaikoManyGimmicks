#include "Util/ZipArchive.h"
#include "Util/Encoding.h"
#include "Util/FileIo.h"
#include "stb_image.h"
#include <fstream>

namespace tmg {

namespace {

namespace fs = std::filesystem;

// zip の決まった値 (PKWARE の APPNOTE.TXT)
constexpr std::uint32_t kEndSignature = 0x06054b50;     // 終わりの記録 (End of central directory)
constexpr std::uint32_t kCentralSignature = 0x02014b50; // 目次の 1 つ (Central directory file header)
constexpr std::uint32_t kLocalSignature = 0x04034b50;   // 中身の前の記録 (Local file header)
constexpr size_t kEndSize = 22;
constexpr size_t kCentralSize = 46;
constexpr size_t kLocalSize = 30;
constexpr size_t kMaxComment = 0xffff;
constexpr std::uint16_t kFlagEncrypted = 0x0001;
constexpr std::uint16_t kFlagUtf8 = 0x0800;
constexpr std::uint16_t kStored = 0;
constexpr std::uint16_t kDeflated = 8;
constexpr std::uint16_t kZip64Count = 0xffff;
constexpr std::uint32_t kZip64Value = 0xffffffff;
// 作った OS (version made by の上の 8 ビット) が Unix なら、外の属性の上の 16 ビットが権限 (st_mode)
constexpr unsigned kHostUnix = 3;
constexpr std::uint32_t kUnixTypeMask = 0170000;
constexpr std::uint32_t kUnixLink = 0120000;
constexpr std::uint32_t kUnixExecutable = 0111;
// 1 つのファイルの大きさの上限 (stb の展開は int で数える)
constexpr std::uint32_t kMaxSize = 0x7fffffff;

constexpr std::array<std::uint32_t, 256> kCrcTable = [] {
	std::array<std::uint32_t, 256> table{};
	for (std::uint32_t i = 0; i < 256; ++i) {
		std::uint32_t value = i;
		for (int bit = 0; bit < 8; ++bit) { value = (value & 1) != 0 ? 0xedb88320u ^ (value >> 1) : value >> 1; }
		table[i] = value;
	}
	return table;
}();

std::uint16_t Read16(const unsigned char* p) {
	return std::uint16_t(p[0] | (p[1] << 8));
}

std::uint32_t Read32(const unsigned char* p) {
	return std::uint32_t(p[0]) | (std::uint32_t(p[1]) << 8) | (std::uint32_t(p[2]) << 16) | (std::uint32_t(p[3]) << 24);
}

// 目次の 1 つ
class Entry {
public:
	std::string name; // zip の中の名前 (そのまま)
	unsigned host = 0;
	std::uint16_t flags = 0;
	std::uint16_t method = 0;
	std::uint32_t crc = 0;
	std::uint32_t compressedSize = 0;
	std::uint32_t size = 0;
	std::uint32_t unixMode = 0; // (host が Unix のとき)
	std::uint32_t localOffset = 0;
};

// 目次を読む
bool ReadDirectory(const std::string& bytes, std::vector<Entry>& entries, std::string& error) {
	const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
	const size_t total = bytes.size();
	if (total < kEndSize) {
		error = "zip ではありません";
		return false;
	}
	// 終わりの記録を後ろから探す (その後ろにコメントがあることがある)
	std::optional<size_t> end;
	const size_t lowest = total - kEndSize > kMaxComment ? total - kEndSize - kMaxComment : 0;
	for (size_t at = total - kEndSize + 1; at-- > lowest;) {
		if (Read32(data + at) == kEndSignature) {
			end = at;
			break;
		}
	}
	if (!end) {
		error = "zip ではありません";
		return false;
	}
	const std::uint16_t count = Read16(data + *end + 10);
	const std::uint32_t directorySize = Read32(data + *end + 12);
	const std::uint32_t directoryOffset = Read32(data + *end + 16);
	if (count == kZip64Count || directorySize == kZip64Value || directoryOffset == kZip64Value) {
		error = "zip64 の zip は読めません";
		return false;
	}
	if ((std::uint64_t)directoryOffset + directorySize > *end) {
		error = "zip の目次が壊れています";
		return false;
	}
	size_t at = directoryOffset;
	for (std::uint16_t i = 0; i < count; ++i) {
		if (at + kCentralSize > *end || Read32(data + at) != kCentralSignature) {
			error = "zip の目次が壊れています";
			return false;
		}
		const unsigned char* p = data + at;
		Entry entry;
		entry.host = p[5];
		entry.flags = Read16(p + 8);
		entry.method = Read16(p + 10);
		entry.crc = Read32(p + 16);
		entry.compressedSize = Read32(p + 20);
		entry.size = Read32(p + 24);
		const size_t nameLength = Read16(p + 28);
		const size_t extraLength = Read16(p + 30);
		const size_t commentLength = Read16(p + 32);
		entry.unixMode = Read32(p + 38) >> 16;
		entry.localOffset = Read32(p + 42);
		const size_t next = at + kCentralSize + nameLength + extraLength + commentLength;
		if (next > *end) {
			error = "zip の目次が壊れています";
			return false;
		}
		entry.name.assign(reinterpret_cast<const char*>(p + kCentralSize), nameLength);
		entries.push_back(std::move(entry));
		at = next;
	}
	return true;
}

// 1 つを展開する。できなければ false (error に理由)
bool ExtractEntry(const std::string& bytes, const Entry& entry, const fs::path& folder, std::string& error) {
	if ((entry.flags & kFlagUtf8) == 0 && !Encoding::IsValidUtf8(entry.name)) {
		// (UTF-8 の印が無く、UTF-8 としても読めない名前は、作った PC の文字コード (CP437・Shift_JIS など) で、どれかは分からない)
		error = "名前の文字コードが分かりません (UTF-8 で作った zip にしてください)";
		return false;
	}
	std::string name = entry.name;
	std::replace(name.begin(), name.end(), '\\', '/');
	const bool directory = !name.empty() && name.back() == '/';
	while (!name.empty() && name.back() == '/') { name.pop_back(); }
	const fs::path relative = Encoding::ToPath(name);
	const auto fail = [&](const std::string& reason) {
		error = entry.name + ": " + reason;
		return false;
	};
	if (!FileIo::IsSafeRelative(relative)) { return fail("展開先の外を指す名前です"); }
	if ((entry.flags & kFlagEncrypted) != 0) { return fail("暗号化されています"); }
	if (entry.host == kHostUnix && (entry.unixMode & kUnixTypeMask) == kUnixLink) { return fail("リンクは展開しません"); }
	const fs::path target = folder / relative;
	std::error_code fsError;
	if (directory) {
		fs::create_directories(target, fsError);
		return fsError ? fail(fsError.message()) : true;
	}
	if (entry.compressedSize == kZip64Value || entry.size == kZip64Value) { return fail("zip64 の zip は読めません"); }
	if (entry.compressedSize > kMaxSize || entry.size > kMaxSize) { return fail("大きすぎます"); }

	// 中身 (中身の前の記録の名前・追加の長さは、目次と違うことがある)
	const auto* data = reinterpret_cast<const unsigned char*>(bytes.data());
	const size_t local = entry.localOffset;
	if (local + kLocalSize > bytes.size() || Read32(data + local) != kLocalSignature) { return fail("zip が壊れています"); }
	const size_t start = local + kLocalSize + Read16(data + local + 26) + Read16(data + local + 28);
	if (start + entry.compressedSize > bytes.size()) { return fail("zip が壊れています"); }
	const char* source = bytes.data() + start;
	std::string content;
	if (entry.method == kStored) {
		if (entry.compressedSize != entry.size) { return fail("zip が壊れています"); }
		content.assign(source, entry.size);
	}
	else if (entry.method == kDeflated) {
		content.assign(entry.size, '\0');
		const int written = stbi_zlib_decode_noheader_buffer(content.data(), (int)entry.size, source, (int)entry.compressedSize);
		if (written != (int)entry.size) { return fail("展開できません (Deflate)"); }
	}
	else {
		return fail("圧縮の方式 " + std::to_string(entry.method) + " は読めません (Deflate か無圧縮の zip にしてください)");
	}
	if (ZipArchive::Crc32(std::as_bytes(std::span(content))) != entry.crc) { return fail("壊れています (CRC-32 が違います)"); }

	if (target.has_parent_path()) { fs::create_directories(target.parent_path(), fsError); }
	{
		std::ofstream out(target, std::ios::binary | std::ios::trunc);
		if (!out) { return fail("書けません"); }
		out.write(content.data(), (std::streamsize)content.size());
		out.close();
		if (out.fail()) { return fail("書けません"); }
	}
#ifndef _WIN32
	// (std::filesystem::perms の値は Unix の権限の数と同じ)
	if (entry.host == kHostUnix && (entry.unixMode & kUnixExecutable) != 0) {
		fs::permissions(target, fs::perms(entry.unixMode & kUnixExecutable), fs::perm_options::add, fsError);
	}
#endif
	return true;
}

} // namespace

bool ZipArchive::Extract(const fs::path& zip, const fs::path& folder, std::string& error, const std::atomic<bool>* cancel) {
	const std::optional<std::string> bytes = FileIo::ReadFileBytes(zip);
	if (!bytes) {
		error = Encoding::FromPath(zip) + " を読めません";
		return false;
	}
	std::vector<Entry> entries;
	if (!ReadDirectory(*bytes, entries, error)) { return false; }
	std::error_code fsError;
	fs::create_directories(folder, fsError);
	if (fsError) {
		error = Encoding::FromPath(folder) + ": " + fsError.message();
		return false;
	}
	for (const Entry& entry : entries) {
		if (cancel != nullptr && cancel->load()) {
			error = "止めました";
			return false;
		}
		if (!ExtractEntry(*bytes, entry, folder, error)) { return false; }
	}
	return true;
}

std::uint32_t ZipArchive::Crc32(std::span<const std::byte> data, std::uint32_t crc) {
	crc = ~crc;
	for (const std::byte b : data) { crc = kCrcTable[(crc ^ std::to_integer<std::uint32_t>(b)) & 0xff] ^ (crc >> 8); }
	return ~crc;
}

} // namespace tmg
