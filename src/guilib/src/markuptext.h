#pragma once

#include "label.h"
#include "ActiveText.h"

namespace gui
{
	class Image;

	class MarkupBase : public Label
	{
	public:
		struct TextLine;
		struct Text
		{
			Rect			area;
			size_t			start;
			size_t			len;
			FontPtr			font;
			Color			col;
			bool			selected;
			Color			selcol;
			TextLine*		parent;
			mutable std::string		wideSource;
			mutable std::wstring	wide;
			Text() : area(0.f, 0.f, 0.f, 0.f), start(0), len(0), col(1.f, 1.f, 1.f), selected(false), selcol(1.f, 1.f, 1.f), parent(nullptr) {}

			/// The chunk's characters, len bytes of the text from at, as the
			/// font draws them. Converted when the bytes under the chunk
			/// change, not at every draw.
			const std::wstring& wideText(const std::string& text, size_t at) const;
			bool isHit(point& pt) 
			{ 
				if(!parent) return false;
				Rect rc(area);
				rc.offset(parent->area.getPosition());
				return rc.isPointInRect(pt);
			}
		};

		typedef std::shared_ptr<Text> TextPtr;

		struct Img
		{
			Rect			area;
			const Image*	img;
			Img() : area(0.f, 0.f, 0.f, 0.f) {}
			bool isHit(point& pt) { return area.isPointInRect(pt); }
		};
		typedef std::shared_ptr<Img> ImagePtr;
		
		struct TextLine
		{
			Rect			area;
			size_t			start;
			size_t			len;
			std::vector<TextPtr> children;
			std::vector<ImagePtr> images;
			TextLine() : area(0.f, 0.f, 0.f, 0.f), start(0), len(0) {}
			
			bool isEmpty() { return children.empty() && images.empty(); }
			
			void addChunk(TextPtr chunk, float spacing);
			void addChunk(ImagePtr img)
			{
				if(img)
				{
					images.push_back(img);
					float newheight = img->area.getHeight();
					if(area.getHeight() < newheight)
						area.setHeight(newheight);
				}
			}

			void alignContent();
		};

		typedef std::shared_ptr<TextLine> PTextLine;

		struct TooltipArea
		{
			ActiveText::TextNode*			parent;
			size_t				tooltip;
			std::vector<TextPtr>	masked;
			std::vector<ImagePtr>	maskedimg;
			TooltipArea() : parent(nullptr), tooltip(0) {}

			bool isEmpty() const { return masked.empty() && maskedimg.empty(); }
		};

		typedef std::shared_ptr<TooltipArea> PTooltipArea;

		struct LinkArea
		{
			ActiveText::TextNode*		parent;
			std::string		type;
			size_t			id;
			std::vector<TextPtr>	masked;
			std::vector<ImagePtr>	maskedimg;
			LinkArea() : parent(nullptr), id(0) {}

			bool isEmpty() { return masked.empty() && maskedimg.empty(); }
		};
		typedef std::shared_ptr<LinkArea> PLinkArea;
		

		typedef MarkupBase self_t;
		MarkupBase(System& sys, const std::string& name = std::string());
		virtual ~MarkupBase();

		static const char* GetType() { return "MarkupBase"; }
		const char* getType() const override { return self_t::GetType(); }

		void setText(const std::string& text) override;

		bool onLoad() override;
		void init(xml::node& node) override;
		bool onSized(bool update = true) override;

		/// Keeps its size in a layout: its text does not decide it.
		Size getPreferredSize() override { return WindowBase::getPreferredSize(); }

		void render(const Rect& finalRect, const Rect& finalClip) override;

		virtual void clear();

	protected:
		void parseBBCodes();
		float addTextLine(PTextLine line);

	protected:
		float m_textSpacing;
		float m_listSpacing;
		Rect m_margin;
		float m_minWidth;
		Rect m_viewport;

		std::vector<PTextLine>	m_textlines;
		std::vector<ImagePtr>		m_images;
		std::vector<PTooltipArea>	m_tooltips;
		std::vector<PLinkArea>	m_links;

		ActiveText::Parser m_parser;
	};

	class  MarkupText : public MarkupBase
	{
	public:
		typedef MarkupText self_t;
		MarkupText(System& sys, const std::string& name = std::string());
		virtual ~MarkupText(void);

		static const char* GetType() { return "MarkupText"; }
		const char* getType() const override { return self_t::GetType(); }

		bool onMouseMove() override;
		bool onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state) override;
		bool onMouseEnter() override;
		bool onMouseLeave() override;

		void clear() override;

	protected:
		MarkupText& operator=(const MarkupText&) = delete;
		template<typename T>
		bool isHitChunk(T* p, point& pt);
		void setHovered(LinkArea* p, bool status);
		void setTooltipHover(TooltipArea* p);

		void showTooltip(PTooltipArea p);
		void hideTooltip();

	protected:
		PTooltipArea m_selectedtt;
		PLinkArea m_selectedlnk;
		point m_pt;

		template<typename T>
		struct hittester
		{
			hittester(point& p) : pt(p) {}
			point pt;
			bool operator ()(std::shared_ptr<T>& p)
			{
				return p->isHit(pt);
			}
		};

		template<typename T>
		struct hovertester
		{
			hovertester(point& p, MarkupText& m) : pt(p), parent(m) {}
			point pt;
			MarkupText& parent;
			bool operator ()(std::shared_ptr<T>& p)
			{
				return parent.isHitChunk<T>(p.get(), pt);
			}
		};

		struct hoversetter
		{
			hoversetter(bool s) : status(s) {}
			bool status;
			void operator ()(std::shared_ptr<Text>& p)
			{
				p->selected = status;
			}
		};
	};
}