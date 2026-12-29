#include "windows.h"
#include "../locations.h"
#include "registry.h"

#include <Windows.h>
#include <compressapi.h>
#include <restartmanager.h>
#include <shlobj.h>

#pragma comment(lib, "Advapi32.lib")
#pragma comment(lib, "Cabinet.lib")
#pragma comment(lib, "Ole32.lib")
#pragma comment(lib, "Shell32.lib")
#pragma comment(lib, "Rstrtmgr.lib")
#pragma comment(lib, "Version.lib")

REFLEX_BEGIN_INTERNAL(Installer)

WString FullPath(const KNOWNFOLDERID & id)
{
	PWSTR path = nullptr;
	if (FAILED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &path))) return {};
	auto result = File::CorrectStrokes(WString(path));
	CoTaskMemFree(path);
	return result;
}

bool HasFileUsers(const WString & path)
{
	auto filename = Replace(path, L'/', L'\\');
	auto file = CreateFileW(filename.GetData(), DELETE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
		nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (file != INVALID_HANDLE_VALUE) CloseHandle(file);
	else if (GetLastError() == ERROR_SHARING_VIOLATION) return true;

	DWORD session = 0;
	wchar_t key[CCH_RM_SESSION_KEY + 1];
	if (RmStartSession(&session, 0, key) != ERROR_SUCCESS) return false;
	LPCWSTR paths[] = { filename.GetData() };
	UINT needed = 0;
	UINT count = 0;
	DWORD reboot = 0;
	bool locked = RmRegisterResources(session, 1, paths, 0, nullptr, 0, nullptr) == ERROR_SUCCESS
		&& RmGetList(session, &needed, &count, nullptr, &reboot) == ERROR_MORE_DATA && needed;
	RmEndSession(session);
	return locked;
}

REFLEX_END_INTERNAL

Reflex::Data::Archive::View Installer::Resource(UInt16 id)
{
	auto module = GetModuleHandleW(nullptr);
	auto resource = FindResourceW(module, MAKEINTRESOURCEW(id), MAKEINTRESOURCEW(10));
	if (!resource) return {};
	auto data = LoadResource(module, resource);
	if (!data) return {};
	return { static_cast<const UInt8 *>(LockResource(data)), SizeofResource(module, resource) };
}

Reflex::Data::Archive Installer::Platform::CompressSolid(Data::Archive::View bytes)
{
	REFLEX_ASSERT(bytes.size && bytes.size <= kMaxPayloadFileSize);
	const bool single_block = bytes.size <= kMaxSolidBlockSize;
	const DWORD algorithm = single_block ? COMPRESS_ALGORITHM_LZMS | COMPRESS_RAW : COMPRESS_ALGORITHM_LZMS;
	COMPRESSOR_HANDLE compressor;
	if (!CreateCompressor(algorithm, nullptr, &compressor)) return {};

	DWORD block_size = Max<UInt32>(65536, bytes.size);
	SIZE_T capacity = 0;
	if ((single_block && !SetCompressorInformation(compressor, COMPRESS_INFORMATION_CLASS_BLOCK_SIZE, &block_size, sizeof(block_size)))
		|| Compress(compressor, nullptr, bytes.size, nullptr, 0, &capacity)
		|| GetLastError() != ERROR_INSUFFICIENT_BUFFER)
	{
		CloseCompressor(compressor);
		return {};
	}

	Data::Archive output = Data::Pack(UInt32(bytes.size));
	const auto header_size = output.GetSize();
	output.SetSize(header_size + UInt(capacity));
	SIZE_T stored_size = 0;
	const auto ok = Compress(compressor, bytes.data, bytes.size, output.GetData() + header_size, capacity, &stored_size);
	CloseCompressor(compressor);
	if (!ok) return {};
	output.SetSize(header_size + UInt(stored_size));
	return output;
}

bool Installer::Platform::DecompressSolid(Data::Archive::View bytes, Data::Archive & output)
{
	constexpr auto header_size = sizeof(UInt32);
	if (bytes.size <= header_size) return false;
	const auto size = Data::Unpack<UInt32>(Mid(bytes, 0, header_size));
	if (!size || size > kMaxPayloadFileSize) return false;

	const DWORD algorithm = size <= kMaxSolidBlockSize ? COMPRESS_ALGORITHM_LZMS | COMPRESS_RAW : COMPRESS_ALGORITHM_LZMS;
	DECOMPRESSOR_HANDLE decompressor;
	if (!CreateDecompressor(algorithm, nullptr, &decompressor)) return false;
	output.SetSize(size);
	SIZE_T written = 0;
	const auto ok = Decompress(decompressor, bytes.data + header_size, bytes.size - header_size, output.GetData(), size, &written);
	CloseDecompressor(decompressor);
	return ok && written == size;
}

Reflex::WString Installer::Platform::GetSystemLocation(WString::View id)
{
	if (id == L"AppData") return GetApplicationDataPath();
	if (id == L"ProgramFiles")
	{
		auto path = FullPath(FOLDERID_ProgramFilesX64);
		REFLEX_ASSERT(path);
		return path;
	}
	return {};
}

Reflex::UInt64 Installer::Platform::GetFileVersion(const WString & path)
{
	auto filename = Replace(path, L'/', L'\\');
	DWORD ignored = 0;
	auto size = GetFileVersionInfoSizeW(filename.GetData(), &ignored);
	if (!size) return 0;
	Data::Archive bytes;
	bytes.SetSize(size);
	VS_FIXEDFILEINFO * info = nullptr;
	UINT length = 0;
	if (!GetFileVersionInfoW(filename.GetData(), 0, size, bytes.GetData()) || !VerQueryValueW(bytes.GetData(), L"\\", reinterpret_cast<void **>(&info), &length) || length < sizeof(*info)) return 0;
	return (UInt64(info->dwFileVersionMS) << 32) | info->dwFileVersionLS;
}

bool Installer::Platform::IsInUse(const WString & path)
{
	return File::Exists(path) && !File::IsDirectory(path) && HasFileUsers(path);
}

// Deletes a file or a folder tree. Links are removed, never followed.
Reflex::UInt32 Installer::Platform::RemoveTree(const WString & path)
{
	auto name = Replace(path, L'/', L'\\');
	auto attributes = GetFileAttributesW(name.GetData());
	if (attributes == INVALID_FILE_ATTRIBUTES)
	{
		auto error = GetLastError();
		// Not ready: a drive without a disc or card.
		return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND || error == ERROR_NOT_READY ? ERROR_SUCCESS : error;
	}
	if (attributes & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(name.GetData(), attributes & ~FILE_ATTRIBUTE_READONLY);
	if (!(attributes & FILE_ATTRIBUTE_DIRECTORY))
	{
		if (DeleteFileW(name.GetData())) return ERROR_SUCCESS;
		auto error = GetLastError();
		return error == ERROR_ACCESS_DENIED && HasFileUsers(path) ? ERROR_SHARING_VIOLATION : error;
	}
	if (!(attributes & FILE_ATTRIBUTE_REPARSE_POINT))
	{
		WIN32_FIND_DATAW entry;
		auto find = FindFirstFileW(Join(name, L"\\*").GetData(), &entry);
		if (find != INVALID_HANDLE_VALUE)
		{
			UInt32 error = 0;
			do
			{
				WString::View child(entry.cFileName, UInt(lstrlenW(entry.cFileName)));
				if (child != L"." && child != L"..") error = RemoveTree(Join(path, L"/", child));
			} while (!error && FindNextFileW(find, &entry));
			FindClose(find);
			if (error) return error;
		}
	}
	return RemoveDirectoryW(name.GetData()) ? ERROR_SUCCESS : GetLastError();
}

void Installer::Platform::RemoveEmptyFolder(const WString & path)
{
	RemoveDirectoryW(Replace(path, L'/', L'\\').GetData());
}

// Takes over from an Inno Setup installer: drops its Installed Apps entry and its uninstaller, without running it.
void Installer::Platform::RemoveInnoRegistration(const WString & app_id)
{
	auto subkey = Join(Windows::kUninstallRoot, app_id, L"_is1");
	for (auto view : { KEY_WOW64_64KEY, KEY_WOW64_32KEY })
	{
		HKEY key = nullptr;
		if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, subkey.GetData(), 0, KEY_QUERY_VALUE | view, &key)) continue;
		wchar_t value[1024];
		DWORD bytes = sizeof(value);
		auto error = RegGetValueW(key, nullptr, L"UninstallString", RRF_RT_REG_SZ, nullptr, value, &bytes);
		RegCloseKey(key);
		if (!error)
		{
			auto uninstaller = File::CorrectStrokes(Replace(WString::View(value, UInt(lstrlenW(value))), L"\"", L""));
			auto [folder, name] = File::SplitFilename(uninstaller);
			if (System::IsAbsolutePath(uninstaller) && Left(name, 5) == L"unins")
			{
				for (auto extension : { L"exe", L"dat", L"msg" }) RemoveTree(File::SetExtension(uninstaller, extension));
			}
		}
		RegDeleteKeyExW(HKEY_LOCAL_MACHINE, subkey.GetData(), view, 0);
	}
}

Reflex::UInt32 Installer::Platform::RunPowerShell(const WString & path, ArrayView<WString> environment, WString & problem, WString * output)
{
	wchar_t system[MAX_PATH];
	auto length = GetSystemDirectoryW(system, MAX_PATH);
	if (!length) return GetLastError();
	if (length >= MAX_PATH) return ERROR_INSUFFICIENT_BUFFER;

	auto base = GetEnvironmentStringsW();
	if (!base) return GetLastError();
	Array<WString> variables(environment);
	for (auto p = static_cast<const wchar_t *>(base); *p; p += lstrlenW(p) + 1)
	{
		if (_wcsnicmp(p, L"INSTALL_", 8) != 0) variables.Push(p);
	}
	FreeEnvironmentStringsW(base);
	Sort(variables, [](const WString & a, const WString & b) { return _wcsicmp(a.GetData(), b.GetData()) < 0; });
	WString block;
	for (auto & variable : variables)
	{
		block.Append(variable);
		block.Push(0);
	}
	block.Push(0);

	auto exe = Join(WString::View(system, length), L"\\WindowsPowerShell\\v1.0\\powershell.exe");
	auto command = Join(L"\"", exe, L"\" -NoProfile -NonInteractive -ExecutionPolicy RemoteSigned -File \"", Replace(path, L'/', L'\\'), L"\"");
	STARTUPINFOW startup{};
	startup.cb = sizeof(startup);
	PROCESS_INFORMATION child{};
	constexpr DWORD flags = CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW;
	HANDLE read = nullptr, write = nullptr;
	if (output)
	{
		SECURITY_ATTRIBUTES inherit = { sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE };
		if (!CreatePipe(&read, &write, &inherit, 0)) return GetLastError();
		SetHandleInformation(read, HANDLE_FLAG_INHERIT, 0);
		startup.dwFlags = STARTF_USESTDHANDLES;
		startup.hStdOutput = write;
	}
	auto started = CreateProcessW(exe.GetData(), command.GetData(), nullptr, nullptr, output != nullptr, flags, block.GetData(), system, &startup, &child);
	auto start_error = started ? ERROR_SUCCESS : GetLastError();
	if (write) CloseHandle(write);
	if (output && started)
	{
		Data::Archive bytes;
		UInt8 chunk[4096];
		DWORD received = 0;
		while (ReadFile(read, chunk, sizeof(chunk), &received, nullptr) && received) bytes.Append(Data::Archive::View{ chunk, received });
		auto text = Replace(Data::DecodeUTF8(bytes), L"\r\n", L"\n");
		if (text && text.GetFirst() == 0xfeff) text.Remove(0);
		*output = Trim(ToView(text));
	}
	if (read) CloseHandle(read);
	if (!started)
	{
		auto error = start_error;
		problem.Append(L" (CreateProcessW, Windows PowerShell)");
		return error;
	}
	CloseHandle(child.hThread);
	UInt32 error = 0;
	DWORD status = 0;
	if (WaitForSingleObject(child.hProcess, INFINITE) == WAIT_FAILED || !GetExitCodeProcess(child.hProcess, &status)) error = GetLastError();
	CloseHandle(child.hProcess);
	if (error) return error;
	if (!status) return 0;
	if (status == kRestartRequired) return kRestartRequired;
	problem.Append(Join(L" (PowerShell exit code ", ToWString(UInt32(status)), L")"));
	return kScriptFailed;
}

Reflex::UInt32 Installer::Platform::RegisterUninstall(const Data::PropertySet & package, const WString & id, const WString & exe)
{
	auto subkey = Join(Windows::kUninstallRoot, id);
	HKEY key = nullptr;
	auto error = RegCreateKeyExW(HKEY_LOCAL_MACHINE, subkey.GetData(), 0, nullptr, 0,
		KEY_SET_VALUE | KEY_WOW64_64KEY, nullptr, &key, nullptr);
	if (error) return error;
	auto set = [&](const wchar_t * field, const WString & value)
	{
		if (!error) error = RegSetValueExW(key, field, 0, REG_SZ,
			reinterpret_cast<const BYTE *>(value.GetData()), DWORD((value.GetSize() + 1) * sizeof(wchar_t)));
	};
	auto publisher = Data::GetWString(package, "vendor");
	set(L"DisplayName", Join(publisher, L" - ", Data::GetWString(package, "product")));
	set(L"Publisher", WString(publisher));
	set(L"DisplayVersion", WString(Data::GetWString(package, "version")));
	auto command = Windows::UninstallCommand(exe);
	set(L"UninstallString", command);
	set(L"QuietUninstallString", Join(command, L" --silent"));
	RegCloseKey(key);
	if (error || !Data::GetBool(package, "upgrade_inno_in_place")) return error;

	auto old_key = Join(Windows::kUninstallRoot, L"{", id, L"}_is1");
	for (auto view : { KEY_WOW64_64KEY, KEY_WOW64_32KEY })
	{
		auto removed = RegDeleteKeyExW(HKEY_LOCAL_MACHINE, old_key.GetData(), view, 0);
		if (removed != ERROR_SUCCESS && removed != ERROR_FILE_NOT_FOUND) return removed;
	}
	return ERROR_SUCCESS;
}

Reflex::UInt32 Installer::Platform::ReplaceDestination(const WString & staged, const WString & path)
{
	if (MoveFileExW(staged.GetData(), path.GetData(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return ERROR_SUCCESS;
	auto error = GetLastError();
	return error == ERROR_ACCESS_DENIED && HasFileUsers(path) ? ERROR_SHARING_VIOLATION : error;
}

Reflex::WString Installer::Platform::ErrorMessage(UInt32 error)
{
	if (error == kWriteFailed) return L"Could not write the installation file.";
	wchar_t message[512] = {};
	auto length = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, error, 0, message, 512, nullptr);
	return Join(Trim(WString::View(message, length)), L" (", ToWString(error), L")");
}

bool Installer::Platform::IsLocked(UInt32 error)
{
	return error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION || error == ERROR_USER_MAPPED_FILE;
}

bool Installer::Platform::CanRetryInstall(UInt32 error)
{
	return IsLocked(error);
}
