#pragma once

#include <guilib/guilib.h>

#include <cstdio>
#include <cstring>
#include <string>

namespace gui
{
	namespace platform
	{
		/// Reads GUI data files from one directory on disk.
		class filesystem : public gui::filesystem
		{
		public:
			/// root is the data directory; a trailing separator is added if missing.
			explicit filesystem(const std::string& root)
			{
				std::string dir = root;
				if (!dir.empty() && dir.back() != '/' && dir.back() != '\\')
					dir += '/';
				m_roots.push_back(dir);
			}

			static bool exists(const std::string& path)
			{
				FILE* fp = fopen(path.c_str(), "rb");
				if (!fp) return false;
				fclose(fp);
				return true;
			}

			std::string load_text(const std::string& filename) override
			{
				std::string out;
				read(filename, out);
				return out;
			}

			gui::data_ptr load_binary(const std::string& filename) override
			{
				std::string bytes;
				if (!read(filename, bytes) || bytes.empty())
					return gui::data_ptr();

				gui::data_ptr out(new gui::data);
				out->ptr = new char[bytes.size()];
				out->size = bytes.size();
				memcpy(out->ptr, bytes.data(), bytes.size());
				return out;
			}

		private:
			// The data files name each other with Windows separators.
			std::string resolve(std::string filename)
			{
				for (char& c : filename)
					if (c == '\\') c = '/';
				return get_root_dir(0) + filename;
			}

			bool read(const std::string& filename, std::string& out)
			{
				FILE* fp = fopen(resolve(filename).c_str(), "rb");
				if (!fp) return false;
				char buffer[4096];
				size_t n;
				while ((n = fread(buffer, 1, sizeof(buffer), fp)) > 0)
					out.append(buffer, n);
				fclose(fp);
				return true;
			}
		};
	}
}
