#pragma once

#include <guilib/guilib.h>

#include <cstdio>
#include <ctime>
#include <iostream>
#include <string>

namespace gui
{
	namespace platform
	{
		/// Writes GUI log messages to the console and, when a file name is
		/// given and can be opened, to that file as well.
		class log : public ::gui::log
		{
		public:
			explicit log(const std::string& filename = std::string())
				: m_file(filename.empty() ? nullptr : fopen(filename.c_str(), "w"))
				, m_errors(0)
			{
			}

			~log()
			{
				if (m_file)
					fclose(m_file);
			}

			log(const log&) = delete;
			log& operator=(const log&) = delete;

			/// Number of messages written at error level or above.
			unsigned errors() const { return m_errors; }

			void write(log::level l, const std::string& msg) override
			{
				static const char* type2str[log::log_levels_num] = { "sys", "msg", "wrn", "ERR", "CRITICAL" };
				const char* type = type2str[l];
				if (l >= log::error)
					++m_errors;

				const time_t now = time(nullptr);
				struct tm local;
#ifdef _WIN32
				localtime_s(&local, &now);
#else
				localtime_r(&now, &local);
#endif

				char stamp[40] = { 0 };
				strftime(stamp, sizeof(stamp), "%H:%M:%S", &local);
				std::cout << "[" << stamp << "][" << type << "] " << msg << std::endl;

				if (!m_file)
					return;

				strftime(stamp, sizeof(stamp), "%Y.%m.%d %H:%M:%S", &local);
				fprintf(m_file, "[%s][%s] %s\n", stamp, type, msg.c_str());
				fflush(m_file);
			}

		private:
			FILE* m_file;
			unsigned m_errors;
		};
	}
}
