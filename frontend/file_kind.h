#pragma once
#include <string>

namespace frontend {
enum class FileKind { Unknown, Program, Disk, Cartridge, Tape };
// Works out what a file is, from its content first and its extension second.
// The path is UTF-8. A file that cannot be opened is Unknown.
FileKind detect_file_kind(const std::string& utf8_path);
const char* file_kind_name(FileKind kind);
}
