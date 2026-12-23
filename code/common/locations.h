#pragma once

#include "package_format.h"

namespace Installer
{
	inline bool IsPathComponent(WString::View name)
	{
		return name && name != L"." && name != L".." && !Search(name, L'/') && !Search(name, L'\\')
			&& !Search(name, L'\n') && !Search(name, L'\r');
	}

	namespace Platform
	{
		WString GetSystemLocation(WString::View id);
	}

	inline WString GetApplicationDataPath()
	{
		auto path = System::GetPath(System::kPathApplicationData);
		File::Detail::RemoveTrailingStroke(path);
		REFLEX_ASSERT(path);
		return path;
	}

	inline WString ExpandPath(WString::View path, const Data::PropertySet & manifest,
		const Data::PropertySet & overrides = Data::PropertySet::null, UInt depth = 0)
	{
		auto locations = Data::GetPropertySetArray(manifest, "locations");
		if (depth > locations.size) return {};
		WString expanded;
		while (auto token = Search(path, L"$("))
		{
			expanded.Append(Left(path, token.value));
			path = Mid(path, token.value + 2);
			auto end = Search(path, L')');
			if (!end || !end.value) return {};
			auto id = Left(path, end.value);
			WString value;
			if (id == L"Product" || id == L"Vendor")
			{
				value = Data::GetWString(manifest, id == L"Product" ? K32("product") : K32("vendor"));
			}
			else if (value = Platform::GetSystemLocation(id); !value)
			{
				for (auto & location : locations)
				{
					if (Data::GetWString(location, "name") != id) continue;
					if (auto chosen = Data::GetWString(overrides, Data::GetKey32(location, "id"))) value = chosen;
					else
					{
						auto expression = Data::GetWString(location, "path");
						value = ExpandPath(expression, manifest, overrides, depth + 1);
					}
					break;
				}
			}
			if (!value) return {};
			expanded.Append(value);
			path = Mid(path, end.value + 1);
			if (value.GetLast() == L'/' && path && (path.GetFirst() == L'/' || path.GetFirst() == L'\\')) path = Mid(path, 1);
		}
		expanded.Append(path);
		return expanded;
	}
}
