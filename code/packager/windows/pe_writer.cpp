#include "pe_writer.h"

#define NOMINMAX
#include <Windows.h>

REFLEX_BEGIN_INTERNAL(Installer)

void Require(bool condition, CString::View message)
{
	if (!condition) throw CString(message);
}

void AddResource(HANDLE update, UInt16 id, Data::Archive::View bytes, UInt16 type = 10)
{
	Require(bytes.size && UpdateResourceW(update, MAKEINTRESOURCEW(type), MAKEINTRESOURCEW(id),
		MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL), const_cast<UInt8 *>(bytes.data), DWORD(bytes.size)),
		Join("Cannot embed setup resource ", ToCString(UInt32(id))));
}

void AddIcon(HANDLE update, Data::Archive::View icon)
{
	Require(icon.size >= 6 && !icon[0] && !icon[1] && icon[2] == 1 && !icon[3], "Invalid Windows icon header");
	auto count = UInt(icon[4]) + (UInt(icon[5]) << 8);
	Require(count && count <= 256 && icon.size >= 6 + count * 16, "Invalid Windows icon directory");
	auto read_u32 = [](const UInt8 * data)
	{
		return UInt32(data[0]) | (UInt32(data[1]) << 8) | (UInt32(data[2]) << 16) | (UInt32(data[3]) << 24);
	};
	Data::Archive group(Left(icon, 6));
	for (UInt i = 0; i < count; ++i)
	{
		auto entry = Mid(icon, 6 + i * 16, 16);
		auto size = read_u32(entry.data + 8);
		auto offset = read_u32(entry.data + 12);
		Require(size && offset >= 6 + count * 16 && offset <= icon.size && size <= icon.size - offset, "Invalid Windows icon image");
		auto id = UInt16(300 + i);
		AddResource(update, id, Mid(icon, offset, size), 3);
		group.Append(Left(entry, 12));
		group.Push(UInt8(id));
		group.Push(UInt8(id >> 8));
	}
	AddResource(update, 1, group, 14);
}

REFLEX_END_INTERNAL

void Installer::EmbedWindowsPackage(const WString & staging, Data::Archive::View icon, const Function<void(const AddPackageResource &)> & write)
{
	auto update = BeginUpdateResourceW(staging.GetData(), FALSE);
	Require(update != nullptr, "Cannot open the setup executable for packaging");
	try
	{
		write([update](UInt16 id, Data::Archive::View bytes) { AddResource(update, id, bytes); });
		if (icon.size) AddIcon(update, icon);
	}
	catch (...)
	{
		EndUpdateResourceW(update, TRUE);
		throw;
	}

	if (!EndUpdateResourceW(update, FALSE))
	{
		auto error = GetLastError();
		throw Join("Cannot save setup resources (Windows error ", ToCString(UInt32(error)), ")");
	}
}
