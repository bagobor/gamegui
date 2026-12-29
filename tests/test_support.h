// Shared by the headless tests: a render device that draws nothing, a
// filesystem rooted at the data directory (and one that reads a test's own
// files from tests/data), a log that collects what the library reports, and
// a CHECK helper that counts failures.
#pragma once

#include "guilib.h"
#include "src/properties.h"

#include <props/props.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace test_support
{
	struct NullTexture : gui::Texture
	{
		explicit NullTexture(gui::RenderDevice& owner) : gui::Texture(owner)
		{
			m_size = gui::Size(256.f, 256.f);
			m_format = PF_RGBA8888;
		}

		void update(const void*, size_t, unsigned int width, unsigned int height, PixelFormat format) override
		{
			m_size = gui::Size((float)width, (float)height);
			m_format = format;
		}
	};

	struct NullDevice : gui::RenderDevice
	{
		NullDevice()
		{
			viewport.x = 0; viewport.y = 0; viewport.w = 1024; viewport.h = 768;
		}

		gui::TexturePtr createTexture(const void* data, size_t size, unsigned int width, unsigned int height, gui::Texture::PixelFormat format) override
		{
			gui::TexturePtr t = std::make_shared<NullTexture>(*this);
			t->update(data, size, width, height, format);
			return t;
		}

		gui::TexturePtr createTexture(const std::string&) override
		{
			return std::make_shared<NullTexture>(*this);
		}

		void renderImmediate(const gui::QuadInfo&, gui::Texture*, bool) override {}
		void render(const gui::Batches& batches, const gui::Quads& all, size_t num_batches, gui::Size) override
		{
			batchesDrawn = num_batches;
			batchesHeld = batches.size();
			quadsDrawn = 0;
			drawn.clear();
			for (size_t i = 0; i < num_batches && i < batches.size(); ++i)
			{
				quadsDrawn += batches[i].numQuads;
				for (size_t q = 0; q < batches[i].numQuads; ++q)
					drawn.push_back(all[batches[i].startQuad + q]);
			}
			quads.assign(all.begin(), all.begin() + (quadsDrawn < all.size() ? quadsDrawn : all.size()));
		}

		// the last frame handed to render()
		size_t batchesDrawn = 0;
		size_t batchesHeld = 0;
		size_t quadsDrawn = 0;
		gui::Quads quads;
		// its quads, batch by batch
		std::vector<gui::QuadInfo> drawn;
	};

	struct DiskFilesystem : gui::filesystem
	{
		explicit DiskFilesystem(const std::string& root)
		{
			m_roots.push_back(root);
		}

		// The data files name each other with Windows separators.
		virtual std::string resolve(std::string filename)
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
			do
			{
				n = fread(buffer, 1, sizeof(buffer), fp);
				out.append(buffer, n);
			} while (n == sizeof(buffer)); // a short read is the end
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

			return std::make_shared<gui::data>(bytes.data(), bytes.size());
		}
	};

	/// A DiskFilesystem that reads the files under one prefix, such as
	/// "automation/", from a second directory: a test keeps its own data
	/// in tests/data and takes everything else from bin/data. Both text
	/// and binary reads go there.
	struct TestDataFilesystem : DiskFilesystem
	{
		TestDataFilesystem(const std::string& dataRoot, const std::string& testDataRoot, const std::string& overlayPrefix)
			: DiskFilesystem(dataRoot), testRoot(testDataRoot), prefix(overlayPrefix)
		{
			if (testRoot.empty() || testRoot[testRoot.size() - 1] != '/')
				testRoot += '/';
		}

		std::string resolve(std::string filename) override
		{
			for (char& c : filename)
				if (c == '\\') c = '/';
			if (filename.compare(0, prefix.size(), prefix) == 0)
				return testRoot + filename;
			return DiskFilesystem::resolve(filename);
		}

		std::string testRoot;
		std::string prefix;
	};

	struct CollectingLog : gui::log
	{
		std::vector<std::string> errors;
		std::vector<std::string> messages;   // every non-error message, warnings included
		std::vector<std::string> warnings;   // the warnings alone
		bool quiet = false;                  // collect without printing
		bool quietErrors = false;            // errors too: for a test that expects one

		void write(level l, const std::string& msg) override
		{
			if (l >= error)
			{
				errors.push_back(msg);
				if (!quietErrors)
					printf("[error] %s\n", msg.c_str());
			}
			else if (l != system)
			{
				messages.push_back(msg);
				if (l == warning)
					warnings.push_back(msg);
				if (!quiet)
					printf("[log] %s\n", msg.c_str());
			}
		}
	};

	// A window that counts the calls of its setters, for the tests that
	// count writes. Stubborn's setter keeps the old value.
	struct ProbeWindow : gui::WindowBase
	{
		explicit ProbeWindow(gui::System& sys, const std::string& name = std::string()) : gui::WindowBase(sys, name) {}

		static const char* GetType() { return "ProbeWindow"; }
		const char* getType() const override { return GetType(); }

		bool getFlag() const { return flag; }
		void setFlag(bool v) { flag = v; ++flagSets; }
		float getLevel() const { return level; }
		void setLevel(float v) { level = v; ++levelSets; }
		float getStubborn() const { return stubborn; }
		void setStubborn(float) { ++stubbornSets; }
		int getCount() const { return count; }
		void setCount(int v) { count = v; }

		bool flag = false;
		int count = 0;
		float level = 0.f;
		float stubborn = 0.f;
		int flagSets = 0;
		int levelSets = 0;
		int stubbornSets = 0;
	};

	/// Registers ProbeWindow's properties. Call it before the first System
	/// is made: the property table reads the registry once.
	inline void registerProbeWindow()
	{
		static bool done = false;
		if (done) return;
		done = true;
		gui::registerWindowProperties();
		props::registry::class_<ProbeWindow>("ProbeWindow").base<gui::WindowBase>()
			.reg("Flag", &ProbeWindow::getFlag, &ProbeWindow::setFlag)
			.reg("Level", &ProbeWindow::getLevel, &ProbeWindow::setLevel)
			.reg("Stubborn", &ProbeWindow::getStubborn, &ProbeWindow::setStubborn)
			.reg("Count", &ProbeWindow::getCount, &ProbeWindow::setCount, "min=0");
	}

	inline int g_failures = 0;
	inline int g_checks = 0;

	/// Prints "FAIL: name" and counts the failure when cond is false.
	inline bool check(bool cond, const char* name)
	{
		++g_checks;
		if (!cond)
		{
			++g_failures;
			printf("FAIL: %s\n", name);
		}
		return cond;
	}
}

#define CHECK(cond, name) ::test_support::check((cond), (name))
