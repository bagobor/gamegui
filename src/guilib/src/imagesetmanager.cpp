#include "stdafx.h"
#include "imagesetmanager.h"

#include "system.h"
#include "renderer.h"
#include "memorystats.h"
#include "utils.h"

namespace gui
{
	Image::Image(Imageset* parent, const std::string& name, const Size& sz, SubImages& data, bool isAdditiveBlend)
		: m_size(sz)
		, m_parent(parent)
		, m_name(name)
		, m_isAdditiveBlend(isAdditiveBlend)
	{
		m_data.swap(data);
		for (const SubImage& sub : m_data)
		{
			m_hasFieldLayers = m_hasFieldLayers || sub.isField();
			m_hasGlassLayers = m_hasGlassLayers || sub.m_glass > 0.f;
		}
	}

	Image::Image() : m_parent(nullptr)
	{
	}

	namespace
	{
		// "n" for all four sides, "horizontal vertical" or "left top right bottom"
		Rect StringToSides(const std::string& str)
		{
			float v[4] = { 0.f, 0.f, 0.f, 0.f };
			const int n = sscanf(str.c_str(), "%f %f %f %f", &v[0], &v[1], &v[2], &v[3]);
			if (n == 1)
				return Rect(v[0], v[0], v[0], v[0]);
			if (n == 2)
				return Rect(v[0], v[1], v[0], v[1]);
			return Rect(v[0], v[1], v[2], v[3]);
		}
	}

	Imageset::Imageset(System& sys, const std::string& name, xml::node* imgset)
		: m_name(name)
	{
		Load(imgset, name, sys);
	}

	Imageset::Imageset(const std::string& name)
		: m_name(name)
	{
	}

	size_t Imageset::AppendTexture(TexturePtr tex)
	{
		Textures::iterator it = std::find(m_textures.begin(), m_textures.end(), tex);
		if(it != m_textures.end())
			return it - m_textures.begin();
		m_textures.push_back(tex);
		return m_textures.size() - 1;
	}

	bool Imageset::DefineImage(const std::string& name, const Size& sz, Image::SubImages& data)
	{
		Images::iterator it = m_images.find(name);
		if(it != m_images.end())
			return false;
		// TODO: optimize multiple copy
		Image img(this, name, sz, data);
		m_images.insert(std::make_pair(name, img));
		return true;
	}

	bool Imageset::Load(xml::node* imgset, const std::string& name, System& sys)
	{
		if(imgset)
		{
			xml::node texsnode = imgset->child("Textures");
			if(!texsnode)
			{
				sys.logEvent(log::warning, std::string("The imageset ")
					+ name + " doesn't have any texture information. imageset is unaffected");
				return false;
			}

			xml::node imgsnode = imgset->child("Images");
			if(!imgsnode)
			{
				sys.logEvent(log::warning, std::string("The imageset ")
					+ name + " doesn't have any image information. imageset is unaffected");
				return false;
			}

			typedef std::unordered_map<std::string, size_t> TextureOrdinals;
			TextureOrdinals textureOrdinals;

			xml::node texnode = texsnode.first_child();
			while(!texnode.empty())
			{
				std::string nodename(texnode.name());
				if(nodename == "Texture")
				{
					std::string texname = texnode["id"].value();
					std::string filename = texnode["file"].value();
					if(!texname.size())
						texname = filename;
					TextureOrdinals::iterator it = textureOrdinals.find(texname);
					if(it == textureOrdinals.end())
					{
						TexturePtr tex = sys.getRenderer().createTexture("imageset/" + filename);
						if(tex)
						{
							m_textures.push_back(tex);
							textureOrdinals.insert(std::make_pair(texname, m_textures.size() - 1));
						}
						else
						{
							sys.logEvent(log::warning, std::string("The imageset ")
								+ name + " unable to load texture '" + texname + "', file '"
								+ filename + "'.");
						}
					}
				}
				texnode = texnode.next_sibling();
			}

			xml::node imgnode = imgsnode.first_child();
			while(!imgnode.empty())
			{
				std::string nodename(imgnode.name());
				if(nodename == "Image")
				{
					std::string imgname = imgnode["id"].value();
					float width = imgnode["width"].as_float();
					float height = imgnode["height"].as_float();
					bool isAdditiveBlend = imgnode["additive"].as_bool();

					Image::SubImages subImages;

					xml::node rectnode = imgnode.first_child();
					for(; !rectnode.empty(); rectnode = rectnode.next_sibling())
					{
						if (std::string(rectnode.name()) != "Rect") continue;

						// no texture named: the first one the imageset loaded
						std::string texname = rectnode["texture"].value();
						TextureOrdinals::iterator it = textureOrdinals.find(texname);
						if (texname.empty() ? m_textures.empty() : it == textureOrdinals.end()) {
							sys.logEvent(log::warning, std::string("The imageset ")
								+ name + " can't find texture '" + texname + "' for the image '"
								+ imgname + "'.");
							continue;
						}

						SubImage sub;
						sub.m_ordinal = texname.empty() ? 0 : it->second;

						sub.m_src.m_left = static_cast<float>(rectnode["left"].as_int());
						sub.m_src.m_top = static_cast<float>(rectnode["top"].as_int());
						sub.m_src.m_right = static_cast<float>(rectnode["right"].as_int());
						sub.m_src.m_bottom = static_cast<float>(rectnode["bottom"].as_int());

						sub.m_offset.x = rectnode["x"].as_float();
						sub.m_offset.y = rectnode["y"].as_float();

						if (!rectnode["CropLeft"].empty())
						{
							float cropx = static_cast<float>(rectnode["CropLeft"].as_int());
							float cropy = static_cast<float>(rectnode["CropTop"].as_int());
							float w = static_cast<float>(rectnode["OrigWidth"].as_int());
							float h = static_cast<float>(rectnode["OrigHeight"].as_int());
							sub.m_crop = Rect(point(cropx, cropy), Size(w, h));
						}

						// a distance field layer: field="<spread in texels>"
						sub.m_fieldSpread = rectnode["field"].as_float();
						if (sub.isField())
						{
							if (sub.m_src.getWidth() <= 2.f * sub.m_fieldSpread || sub.m_src.getHeight() <= 2.f * sub.m_fieldSpread)
							{
								sys.logEvent(log::warning, std::string("The imageset ")
									+ name + ": the field rectangle of the image '" + imgname
									+ "' is no larger than its margins. Skipping this rectangle...");
								continue;
							}
							// the shape's box in the image: the whole image unless sized
							const float w = rectnode["width"].empty() ? width - sub.m_offset.x : rectnode["width"].as_float();
							const float h = rectnode["height"].empty() ? height - sub.m_offset.y : rectnode["height"].as_float();
							sub.m_fieldBox = Rect(sub.m_offset, Size(w, h));

							// corners that keep their size: slice="<units>", cut
							// from sliceTexels of the shape (half of it by default)
							if (!rectnode["slice"].empty())
							{
								sub.m_slice = StringToSides(rectnode["slice"].value());
								const float inner_w = sub.m_src.getWidth() - 2.f * sub.m_fieldSpread;
								const float inner_h = sub.m_src.getHeight() - 2.f * sub.m_fieldSpread;
								sub.m_sliceTexels = Rect(0.5f * inner_w, 0.5f * inner_h, 0.5f * inner_w, 0.5f * inner_h);
								if (!rectnode["sliceTexels"].empty())
								{
									const Rect t = StringToSides(rectnode["sliceTexels"].value());
									if (t.m_left >= 0.f && t.m_right >= 0.f && t.m_left + t.m_right <= inner_w
										&& t.m_top >= 0.f && t.m_bottom >= 0.f && t.m_top + t.m_bottom <= inner_h)
										sub.m_sliceTexels = t;
									else
										sys.logEvent(log::warning, std::string("The imageset ")
											+ name + ": sliceTexels of the image '" + imgname
											+ "' do not fit its shape. Using half of it...");
								}
								// a side with no corner takes no texels either
								if (sub.m_slice.m_left <= 0.f) sub.m_slice.m_left = sub.m_sliceTexels.m_left = 0.f;
								if (sub.m_slice.m_top <= 0.f) sub.m_slice.m_top = sub.m_sliceTexels.m_top = 0.f;
								if (sub.m_slice.m_right <= 0.f) sub.m_slice.m_right = sub.m_sliceTexels.m_right = 0.f;
								if (sub.m_slice.m_bottom <= 0.f) sub.m_slice.m_bottom = sub.m_sliceTexels.m_bottom = 0.f;
							}

							const float glass = rectnode["glass"].as_float();
							if (glass > 0.f)
							{
								const float r = sub.m_slice.m_left;
								if (r > 0.f && sub.m_slice == Rect(r, r, r, r) && rectnode["sliceTexels"].empty())
								{
									sub.m_glass = (std::min)(glass, 1.f);
									const float shift = rectnode["refraction"].as_float();
									sub.m_refraction = shift > 0.f ? (std::min)(shift, 2.f * r) : 0.f;
								}
								else
									sys.logEvent(log::warning, "Glass on '" + imgname + "' needs a uniform slice and no sliceTexels.");
							}

							if (!rectnode["color"].empty())
								sub.m_color = StringToColor(rectnode["color"].value());
							TextEffects& fx = sub.m_effects;
							if (!rectnode["outline"].empty())
								fx.outlineColor = StringToColor(rectnode["outline"].value());
							if (!rectnode["outlineWidth"].empty())
								fx.outlineWidth = rectnode["outlineWidth"].as_float();
							if (!rectnode["glow"].empty())
								fx.glowColor = StringToColor(rectnode["glow"].value());
							if (!rectnode["glowSize"].empty())
								fx.glowSize = rectnode["glowSize"].as_float();
							if (!rectnode["shadow"].empty())
								fx.shadowColor = StringToColor(rectnode["shadow"].value());
							if (!rectnode["shadowOffset"].empty())
								fx.shadowOffset = StringToPoint(rectnode["shadowOffset"].value());
							if (!rectnode["shadowSoftness"].empty())
								fx.shadowSoftness = rectnode["shadowSoftness"].as_float();
						}
						subImages.push_back(sub);
					}
					if(!subImages.empty())
					{
						// TODO: optimize multiple copy
						Image image(this, imgname, Size(width, height), subImages, isAdditiveBlend);
						if (!imgnode["bleed"].empty())
							image.setBleed(StringToSides(imgnode["bleed"].value()));
						m_images.insert(std::make_pair(imgname, image));
					}
					else
					{
						sys.logEvent(log::warning, std::string("The imageset ")
							+ name + " can't find any rectangles for the image '"
							+ imgname + "'. Skipping this image...");
					}
				}
				imgnode = imgnode.next_sibling();
			}

			return true;
		}
		return false;
	}

	const Image* Imageset::GetImage(const std::string& name) const
	{
		Images::const_iterator it = m_images.find(name);
		if(it != m_images.end())
			return &it->second;
		return nullptr;
	}

	size_t Imageset::memoryUsage() const
	{
		size_t bytes = sizeof(*this) + m_name.capacity();
		bytes += m_textures.capacity() * sizeof(TexturePtr);
		for (const auto& entry : m_images)
		{
			bytes += sizeof(entry) + kHashNodeOverhead + entry.first.capacity();
			bytes += entry.second.name().capacity() + entry.second.count() * sizeof(SubImage);
		}
		bytes += m_images.bucket_count() * sizeof(void*);
		return bytes;
	}

	const Image* Imageset::GetImageByIdx(size_t idx) const
	{
		if(idx < ImagesCount())
		{
			Images::const_iterator it = m_images.begin();
			std::advance(it, idx);
			return &it->second;
		}
		return nullptr;
	}

	ImagesetPtr ImagesetManager::createEmpty(System& sys, const std::string& name)
	{
		xml::node empty;
		return Produce(sys, name, empty);
	}

	ImagesetPtr ImagesetManager::create(System& sys, xml::node& imgset)
	{
		std::string name = imgset["id"].value();
		return Produce(sys, name, imgset);
	}

	ImagesetPtr ImagesetManager::Produce(System& sys, const std::string& name, xml::node& imgset)
	{
		ImagesetPtr retval;
		if (name.empty()) return retval;

		ImagesetRegistry::iterator it = m_registry.find(name);
		if(it == m_registry.end())
		{
			retval.reset(new Imageset(sys, name, &imgset));
			ImagesetWeakPtr weak = retval;
			m_registry.insert(std::make_pair(name, weak));
			return retval;
		}

		ImagesetWeakPtr& weak = it->second;
		retval = weak.lock();
		if(retval)
			return retval;
		retval.reset(new Imageset(sys, name, &imgset));
		weak = retval;

		return retval;
	}

	bool StringToImageOps(const std::string& str, ImageOps& op)
	{
		if(str == "Tile" || str == "tile")
			op = ImageOps::Tile;
		else if(str == "Stretch" || str == "stretch")
			op = ImageOps::Stretch;
		else if (str == "None" || str == "none")
			op = ImageOps::None;
		else if (str == "Zoom" || str == "zoom")
			op = ImageOps::Zoom;
		else if (str == "Center" || str == "center")
			op = ImageOps::Center;
		else
			return false;
		return true;
	}

	ImageOps StringToImageOps(const std::string& str)
	{
		ImageOps op = ImageOps::Stretch;
		StringToImageOps(str, op);
		return op;
	}

	const std::string& ImageOpsToString(ImageOps op)
	{
		if (op > ImageOps::Center) op = ImageOps::Stretch;
		static const std::string type_names[] = { "Stretch", "Tile", "None", "Zoom", "Center" };
		return type_names[(unsigned)op];
	}
}
