#pragma once

#include "rect.h"
#include "size.h"
#include "color.h"
#include "texteffects.h"
#include <memory>
#include <unordered_map>

namespace xml
{
	class node;
};

namespace gui
{
	class System;
	class Imageset;
	class Texture;
	typedef std::shared_ptr<Texture> TexturePtr;

	struct SubImage
	{
		size_t m_ordinal = 0; // ordinal to texture in atlas
		Rect m_src; // area in atlas
		Rect m_crop; // for a cropped images, offset, and original size
		point m_offset; // offset in result image

		// A distance field layer. The texels' alpha is the distance to a
		// shape's outline: 128 on it, more inside, reaching m_fieldSpread
		// texels either side. m_src is the shape's box plus that many texels
		// of margin all round. The layer is drawn in m_color over its
		// effects, the box filling m_fieldBox of the image, and stays sharp
		// at any size. A spread of 0 marks an ordinary sub-image.
		float m_fieldSpread = 0.f;
		Rect m_fieldBox;
		Color m_color = Color(1.f, 1.f, 1.f, 1.f);
		TextEffects m_effects;

		bool isField() const { return m_fieldSpread > 0.f; }
	};

	struct RenderImageInfo
	{
		Texture* texture;
		Rect pixel_rect;
		point offset;
		point crop;
		bool  isAdditiveBlend;
		const SubImage* field;	// the distance field layer this is, or null
	};

	class Image
	{
	public:
		typedef std::vector<SubImage> SubImages;

		/// @brief - Image with regions, if data.size() != 0
		/// @param parent - Ordinals in the sub-images will point to textures in this imageset
		/// @param sz - full image size
		/// @param data - sub-images
		Image(Imageset* parent, const std::string& name, const Size& sz, SubImages& data, bool isAdditiveBlend = false);
		/// @brief - An empty image
		Image();

		const Size& size() const;
		Imageset* parent() const;
		/// @brief - returns count of subimages
		size_t count() const;
		/// @brief - render info for an image
		/// @param info - output
		/// @param subimage - in range [0, GetCount())
		RenderImageInfo getRenderInfo(size_t subimage) const;
		
		const std::string& name() const;

		void setAdditiveBlend(bool is_addivie) { m_isAdditiveBlend = is_addivie; }
		bool getAdditiveBlend()  const { return m_isAdditiveBlend; }

	private:
		Size m_size;
		SubImages m_data;
		Imageset* m_parent;
		std::string m_name;
		bool m_isAdditiveBlend;
	};

	inline const Size& Image::size() const
	{
		return m_size;
	}

	inline Imageset* Image::parent() const
	{
		return m_parent;
	}

	inline size_t Image::count() const
	{
		return m_data.size();
	}

	inline const std::string& Image::name() const
	{
		return m_name;
	}

	/// sample XML:
	//<imageset Name="CoolImageset!">
	//	<Textures>
	//		<Texture Name="UberTex" Filename="test.tga"/>
	//		<Texture Filename="test1.tga"/>
	//	</Textures>
	//	<Images>
	//		<Image Name="test img" Width="100" Height="200" >
	//			<Rect Texture="UberTex" SrcLeft="0" SrcTop="0" SrcRight="100" SrcBottom="100" XPos="0" YPos="0" />
	//			<Rect Texture="test1.tga" SrcLeft="0" SrcTop="0" SrcRight="100" SrcBottom="100" XPos="0" YPos="100"
	//				CropLeft="5" CropTop="5" OrigWidth="110" OrigHeight="110" />
	//		</Image>
	//		<!-- distance field layers: see SubImage and docs/xml-reference.md -->
	//		<Image id="tick box" width="13" height="13">
	//			<Rect texture="fields" left="0" top="0" right="40" bottom="40" field="4"
	//				color="1 1 1 1" outline="0.3 0.3 0.3 1" outlineWidth="1" />
	//		</Image>
	//	</Images>
	//</Imageset>

	class Imageset
	{
	public:
		/// @brief - General way to create and load imageset
		/// @param sys - System reference(load texture, log)
		/// @param name - debug only name
		/// @param imgset - pointer to xml node named "imageset", optional
		Imageset(System& sys, const std::string& name, xml::node* imgset = 0);

		explicit Imageset(const std::string& name);

		/// @brief - New texture pushed back. No texture deletion support!
		/// @param tex - texture ptr
		/// @returns - ordinal to texture, for a SubImage
		size_t AppendTexture(TexturePtr tex);

		/// @brief - Suppose to be used in manual image creation
		/// @param name - image name, used for an access to image
		/// @param sz - full image size
		/// @param data - subimage data - texture coords, and size, output size() == 0 is success
		/// @returns - true if success
		bool DefineImage(const std::string& name, const Size& sz, Image::SubImages& data);

		/// @brief - Used to load from loaded xml
		/// @param imgset - xml node named "imageset"
		/// @param name - debug only name
		/// @returns - true if success
		bool Load(xml::node* imgset, const std::string& name, System& sys);

		/// @brief - loaded texture count
		size_t GetTextureCount() const;
		/// @brief - return the empty texture if ordinal is out of range
		TexturePtr GetTexture(size_t ordinal) const;

		const Image* GetImage(const std::string& name) const;
		const Image* operator[](const std::string& name) const { return GetImage(name); }
		const Image* GetImagePtr(std::string name) const { return GetImage(name); }
		/// @brief - Get image by index
		/// @param idx - [0, ImagesCount())
		/// @returns - ptr, 0 if out of range
		const Image* GetImageByIdx(size_t idx) const;

		const std::string& GetName() const;

		size_t ImagesCount() const;

		/// @brief - estimated bytes of the image table; the textures are not
		/// included, as they are shared and counted where they are made
		size_t memoryUsage() const;

	private:
		typedef std::vector<TexturePtr> Textures;
		Textures m_textures;
		typedef std::unordered_map<std::string, Image> Images;
		Images m_images;
		std::string m_name;
	};

	inline size_t Imageset::GetTextureCount() const
	{
		return m_textures.size();
	}

	inline size_t Imageset::ImagesCount() const
	{
		return m_images.size();
	}

	inline TexturePtr Imageset::GetTexture(size_t ordinal) const
	{
		return ordinal < m_textures.size() ? m_textures[ordinal] : TexturePtr();
	}

	inline const std::string& Imageset::GetName() const
	{
		return m_name;
	}

	typedef std::shared_ptr<Imageset> ImagesetPtr;
	typedef std::weak_ptr<Imageset> ImagesetWeakPtr;

	/// @brief - producing and loading imagesets
	class ImagesetManager
	{
	public:
		/// @brief - create an empty imageset using name
		/// @param name - must be unique, otherwise returned previous
		/// @returns - ptr
		ImagesetPtr createEmpty(System& sys, const std::string& name);
		/// @brief - create an imageset using loaded xml
		/// @param imgsetNode - xml node named "imageset"
		ImagesetPtr create(System& sys, xml::node& imgsetNode);

		void reset() { m_registry.clear(); }
	private:
		ImagesetPtr Produce(System& sys, const std::string& name, xml::node& imgset);

	private:
		typedef std::unordered_map<std::string, ImagesetWeakPtr> ImagesetRegistry;
		ImagesetRegistry m_registry;
	};
}