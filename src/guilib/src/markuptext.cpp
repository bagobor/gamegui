#include "stdafx.h"

#include "markuptext.h"

#include "system.h"
#include "renderer.h"
#include "imagesetmanager.h"
#include "tooltip.h"
#include "utils.h"
#include "eventtypes.h"
#include "font.h"

namespace gui
{
	template<typename T>
	struct TextLinealigner
	{
		TextLinealigner(float f) : height(f) {}
		float height;
		void operator ()(std::shared_ptr<T>& p)
		{
			float h = p->area.getHeight();
			p->area.offset(point(0.f, (height - h) / 2));
		}
	};

	const std::wstring& MarkupBase::Text::wideText(const std::string& text, size_t at) const
	{
		// compare, like the substr this stands in for, throws when the chunk
		// starts past the end of the text
		if (text.compare(at, len, wideSource) != 0)
		{
			wideSource = text.substr(at, len);
			wide = UTF8ToUTF16(wideSource);
		}
		return wide;
	}

	void MarkupBase::TextLine::alignContent()
	{
		float lineheight = area.getHeight();

		std::for_each(children.begin(), children.end(), TextLinealigner<Text>(lineheight));
		std::for_each(images.begin(), images.end(), TextLinealigner<Img>(lineheight));
	}
	
	void MarkupBase::TextLine::addChunk(TextPtr chunk, float spacing)
	{
		if(chunk && chunk->len)
		{
			children.push_back(chunk);
			chunk->parent = this;

			float newheight = spacing * chunk->font->getLineSpacing();
			if(area.getHeight() < newheight)
				area.setHeight(newheight);
		}
	}

	// The length of the token at start_idx: a run of whitespace or a run of
	// anything else, a word. Lines break between tokens.
	static size_t getNextTokenLength(const std::string& text, size_t start_idx, bool& isWhiteSpace)
	{
		static const char* const whitespace = " \n\t\r";
		if (start_idx >= text.length())
			return 0;
		isWhiteSpace = text.find_first_of(whitespace, start_idx) == start_idx;
		const size_t end = isWhiteSpace
			? text.find_first_not_of(whitespace, start_idx)
			: text.find_first_of(whitespace, start_idx);
		return (end == std::string::npos ? text.length() : end) - start_idx;
	}

	// How much of the word text[pos, pos + len) fits in 'room': bytes, cut
	// between characters (never inside a surrogate pair or a letter and its
	// marks), and one character at least. 'width' is how wide that is.
	// 'text' is well-formed UTF-8 (setText sees to it), so the part that
	// fits is as many bytes written out as it was in the text.
	static size_t fitWord(Font& font, const std::string& text, size_t pos, size_t len, float room, float& width)
	{
		const std::wstring wide = UTF8ToUTF16(text.substr(pos, len));
		const std::vector<bool> bounds = graphemeBounds(wide);
		size_t fit = 0;
		width = 0.f;
		for (size_t end = 1; end <= wide.length(); ++end)
		{
			if (!bounds[end])
				continue;
			const float w = font.getTextExtent(wide.substr(0, end));
			if (fit && w > room)
				break;
			fit = end;
			width = w;
			if (w > room)
				break;
		}
		return (std::min)(UTF16ToUTF8(wide.substr(0, fit)).length(), len);
	}

	MarkupBase::MarkupBase(System& sys, const std::string& name) :
		Label(sys, name),
		m_textSpacing(1.2f),
		m_listSpacing(2.0f),
		m_margin(4.f, 4.f, 4.f, 4.f),
		m_minWidth(40.f),
		m_parser(sys)
	{
	}

	MarkupBase::~MarkupBase(void)
	{
		clear();
	}

	void MarkupBase::setText(const std::string& given)
	{
		// The layout keeps byte offsets into the text and measures it as
		// UTF-16. The two agree on well-formed UTF-8 only, so bytes that are
		// not UTF-8 become U+FFFD here, once.
		const std::string text = UTF8ReplaceInvalid(given);
		Label::setText(text);
		if(text.empty())
			return;
		
		m_parser.parseText(text, m_foreColor, m_font);

		m_viewport = m_area;
		m_viewport.m_left += m_margin.m_left;
		m_viewport.m_right -= m_margin.m_right;
		m_viewport.m_top += m_margin.m_top;
		m_viewport.m_bottom -= m_margin.m_bottom;
		if(m_viewport.m_right - m_viewport.m_left < m_minWidth)
			return;

		parseBBCodes();
	}

	void MarkupBase::parseBBCodes()
	{
		clear();
		const float maxwidth = m_viewport.getWidth();
		float height = 0.f;
		
		float xpos = 0.f;
		size_t wordcount = 0;
		PTextLine currentLine;
		TextPtr textChunk;
		ImagePtr imgChunk;
		PTooltipArea tooltipChunk;
		PLinkArea urlChunk;
		float linespacing = m_textSpacing;

		const ActiveText::TextViewVector& v = m_parser.getFormattedOutput();
		ActiveText::TextViewVector::const_iterator i = v.begin();
		ActiveText::TextViewVector::const_iterator end = v.end();
		while(i != end)
		{
			const ActiveText::TextView* tv = (*i).get();
			size_t pos = tv->start;
			size_t len = tv->len;
			size_t last = pos + len;
			std::string text = m_text.substr(pos, len);
			
			if(tv->isNewLine)
			{
				height += addTextLine(currentLine);

				// new paragraph
				currentLine.reset(new TextLine());
				currentLine->area = m_viewport;
				// lines are placed inside the window: the viewport is in the parent's space
				currentLine->area.offset(point(-m_area.m_left, 0.f));
				currentLine->area.m_top = height;
				currentLine->area.setHeight(0.f);
				linespacing = tv->isList ? m_listSpacing : m_textSpacing;
				wordcount = 0;
				xpos = 0.f;
				
				xpos += m_font->getTextExtent("    ");
			}

			{
				textChunk.reset(new Text());
				textChunk->start = pos;
				textChunk->col = tv->col;
				textChunk->font = tv->font;
				textChunk->selcol = tv->col;
				textChunk->selcol.invertColour();
				textChunk->area.m_left = xpos;
				textChunk->area.setHeight(textChunk->font->getLineSpacing());
				textChunk->area.setWidth(0.f);
			}

			if(tv->isTooltip)
			{
				if(tooltipChunk)
				{
					if(tooltipChunk->parent != tv->tooltipnode)
					{
						m_tooltips.push_back(tooltipChunk);
						tooltipChunk.reset(new TooltipArea());
						tooltipChunk->parent = tv->tooltipnode;
						tooltipChunk->tooltip = tv->tooltip;
					}
				}
				else
				{
					tooltipChunk.reset(new TooltipArea());
					tooltipChunk->parent = tv->tooltipnode;
					tooltipChunk->tooltip = tv->tooltip;
				}
			}

			if(tv->isURL)
			{
				if(urlChunk)
				{
					if(urlChunk->parent != tv->urlnode)
					{
						m_links.push_back(urlChunk);
						urlChunk.reset(new LinkArea());
						urlChunk->parent = tv->urlnode;
						urlChunk->type = tv->type;
						urlChunk->id = tv->id;
					}
				}
				else
				{
					urlChunk.reset(new LinkArea());
					urlChunk->parent = tv->urlnode;
					urlChunk->type = tv->type;
					urlChunk->id = tv->id;
				}
			}

			if(!tv->isImage)
			{ // text
				while(pos < last)
				{
					bool white = false;
					size_t nextTokenLen = getNextTokenLength(m_text, pos, white);
					if(pos + nextTokenLen > last)
						nextTokenLen = last - pos;

					if(nextTokenLen == 0)
						break;

					float xlen = tv->font->getTextExtent(m_text.substr(pos, nextTokenLen));

					// A word wider than a whole line is cut: what fits of it
					// stays on this line and the rest goes on to the next,
					// where it is looked at again.
					if(!white && wordcount == 0 && xlen > maxwidth)
					{
						float part = 0.f;
						pos += fitWord(*tv->font, m_text, pos, nextTokenLen, maxwidth - xpos, part);
						xpos += part;
						wordcount++;
						textChunk->area.m_right = xpos;
						continue;
					}

					if(xpos + xlen > maxwidth)
					{
						textChunk->len = pos - textChunk->start;
						if(white)
						{
							// don't allow whitespace in new line
							pos += nextTokenLen;
						}

						currentLine->addChunk(textChunk, linespacing);
						if(tv->isTooltip)
							tooltipChunk->masked.push_back(textChunk);
						if(tv->isURL)
							urlChunk->masked.push_back(textChunk);

						height += addTextLine(currentLine);
						
						{
							// new line
							currentLine.reset(new TextLine());
							currentLine->area = m_viewport;
							// lines are placed inside the window: the viewport is in the parent's space
							currentLine->area.offset(point(-m_area.m_left, 0.f));
							currentLine->area.m_top = height;
							currentLine->area.setHeight(0.f);
							linespacing = tv->isList ? m_listSpacing : m_textSpacing;
							wordcount = 0;
							xpos = 0.f;
						}

						{
							textChunk.reset(new Text());
							textChunk->start = pos;
							textChunk->col = tv->col;
							textChunk->font = tv->font;
							textChunk->selcol = tv->col;
							textChunk->selcol.invertColour();
							textChunk->area.m_left = xpos;
							textChunk->area.setHeight(textChunk->font->getLineSpacing());
							textChunk->area.setWidth(0.f);
						}
					}
					else
					{
						// add next word until width or tag
						pos += nextTokenLen;
						xpos += xlen;
						wordcount++;
						textChunk->area.m_right = xpos;
					}
				}

				// end chunk
				textChunk->len = pos - textChunk->start;
				currentLine->addChunk(textChunk, linespacing);
				if(tv->isTooltip)
					tooltipChunk->masked.push_back(textChunk);
				if(tv->isURL)
					urlChunk->masked.push_back(textChunk);
			}
			else
			{ // image
				imgChunk.reset(new Img());
				const Image* img = tv->img;			
				imgChunk->img = img;
				
				if(img)
				{
					Size imgsize = img->size();

					if(imgsize.width > maxwidth - xpos)
					{
						height += addTextLine(currentLine);
						
						{
							// new line
							currentLine.reset(new TextLine());
							currentLine->area = m_viewport;
							// lines are placed inside the window: the viewport is in the parent's space
							currentLine->area.offset(point(-m_area.m_left, 0.f));
							currentLine->area.m_top = height;
							currentLine->area.setHeight(0.f);
							linespacing = tv->isList ? m_listSpacing : m_textSpacing;
							wordcount = 0;
							xpos = 0.f;
						}					
					}

					imgChunk->area.m_left = m_viewport.m_left - m_area.m_left + xpos;
					imgChunk->area.m_top = /*m_viewport.m_top*/ + currentLine->area.m_top;
					imgChunk->area.m_bottom = imgChunk->area.m_top + imgsize.height;
					imgChunk->area.m_right = imgChunk->area.m_left + imgsize.width;
					xpos += imgsize.width;
					wordcount++;

					currentLine->addChunk(imgChunk);
					m_images.push_back(imgChunk);

					if(tv->isTooltip)
						tooltipChunk->maskedimg.push_back(imgChunk);
					if(tv->isURL)
						urlChunk->maskedimg.push_back(imgChunk);
				}			
			}

			++i;
		}
		
		if(currentLine && !currentLine->isEmpty())
			height += addTextLine(currentLine);
		if(tooltipChunk && !tooltipChunk->isEmpty())
			m_tooltips.push_back(tooltipChunk);
		if(urlChunk && !urlChunk->isEmpty())
			m_links.push_back(urlChunk);

		m_viewport.m_bottom = m_viewport.m_top + height;
		m_area.m_bottom = m_viewport.m_bottom + m_margin.m_bottom;
	}

	float MarkupBase::addTextLine(PTextLine line)
	{
		if(line && !line->isEmpty())
		{
			line->alignContent();
			m_textlines.push_back(line);
			return line->area.getHeight();
		}
		return 0.f;
	}

	void MarkupBase::clear()
	{
		invalidate();
		m_textlines.clear();
		m_images.clear();
		m_tooltips.clear();
		m_links.clear();
	}


	bool MarkupBase::onLoad(void)
	{
		return Label::onLoad();
	}

	bool MarkupBase::onSized(bool update)
	{
		if(update)
		{
			Rect area(m_area);
			area.m_left += m_margin.m_left;
			area.m_right -= m_margin.m_right;
			area.m_top += m_margin.m_top;
			area.m_bottom -= m_margin.m_bottom;
			if(area.m_right - area.m_left >= m_minWidth)
			{
				if(m_viewport != area)
				{
					clear();
					m_viewport = area;
					parseBBCodes();
				}
			}
			else
				clear();
		}
		return WindowBase::onSized(false);
	}


	void MarkupBase::render(const Rect& finalRect, const Rect& finalClip)
	{
		size_t len = m_text.length();
		// Every chunk's effects go under all the glyphs: drawn chunk by
		// chunk, a chunk's glow or outline would cover the chunk before it.
		const TextEffects* effects = textEffects();
		for (int pass = effects ? 0 : 1; pass < 2; ++pass)
		{
			const bool effectsPass = pass == 0;
			std::vector<PTextLine>::const_iterator i = m_textlines.begin();
			std::vector<PTextLine>::const_iterator end = m_textlines.end();
			while(i != end)
			{
				const TextLine* line = (*i).get();
				size_t offset = line->start;
				Rect rl(line->area);

				std::vector<TextPtr>::const_iterator c = line->children.begin();
				std::vector<TextPtr>::const_iterator stop = line->children.end();
				while(c != stop)
				{
					const Text* chunk = (*c).get();
					if(chunk->len > 0 && chunk->len <= len)
					{
						Font* f = chunk->font.get();
						Color col = chunk->selected ? chunk->selcol : chunk->col;
						const std::wstring& buf = chunk->wideText(m_text, chunk->start + offset);
						Rect rc(chunk->area);
						rc.offset(rl.getPosition());
						rc.offset(finalRect.getPosition());
						if (effectsPass)
							f->drawTextEffects(buf, rc, 1.0f, finalClip, LeftAligned, col, 1.f, 1.f, effects);
						else
							f->drawText(buf, rc, 1.0f, finalClip, LeftAligned, col, 1.f, 1.f);
					}

					++c;
				}
				++i;
			}
		}
		Renderer& r = m_system.getRenderer();

		std::vector<ImagePtr>::const_iterator cimg = m_images.begin();
		std::vector<ImagePtr>::const_iterator cimgend = m_images.end();
		while(cimg != cimgend)
		{
			const Img* img = (*cimg).get();
			Rect rc(img->area);
			rc.offset(finalRect.getPosition());
			if (img->img)
			{
				r.draw(*img->img, rc, 1.f, finalClip, m_backColor, ImageOps::Stretch, ImageOps::Stretch);
			}
			++cimg;
		}
	}

	void MarkupBase::init(xml::node& node)
	{
		Label::init(node);

		xml::node setting = node("TextSpacing");
		if(!setting.empty())
		{
			m_textSpacing = (float)atof(setting.first_child().value());
		}

		setting = node("ListSpacing");
		if(!setting.empty())
		{
			m_listSpacing = (float)atof(setting.first_child().value());
		}
		
		setting = node("MinWidth");
		if(!setting.empty())
		{
			m_minWidth = (float)atof(setting.first_child().value());
		}
		setting = node("Margin");
		if(!setting.empty())
		{
			m_margin = StringToRect(setting.first_child().value());
		}
		setting = node("Text");
		if(!setting.empty())
		{
			setText(setting.first_child().value());
		}
	}

	MarkupText::MarkupText(System& sys, const std::string& name) :
		MarkupBase(sys, name)
	{
	}

	MarkupText::~MarkupText(void)
	{
		clear();
	}

	void MarkupText::showTooltip(PTooltipArea p)
	{
		if(p)
		{
			m_selectedtt = p;
			MarkupEventArgs m;
			m.name = "On_MarkupTooltipShow";
			m.id = (unsigned int)p->tooltip;
			callHandler(&m);

			m_system.getTooltip()->show();
		}
	}

	void MarkupText::hideTooltip()
	{
		if(m_selectedtt)
		{
			MarkupEventArgs m;
			m.name = "On_MarkupTooltipHide";
			m.id = (unsigned int)m_selectedtt->tooltip;
			callHandler(&m);

			m_system.getTooltip()->reset();
		}
		m_selectedtt.reset();
	}

	bool MarkupText::onMouseEnter(void)
	{
		hideTooltip();
		m_selectedlnk.reset();
		invalidate();
		return true;
	}

	bool MarkupText::onMouseLeave(void)
	{
		hideTooltip();
		m_selectedlnk.reset();
		invalidate();
		return true;
	}

	bool MarkupText::onMouseMove(void)
	{
		m_pt = transformToWndCoord(m_system.getCursor().getPosition());
		m_pt -= m_area.getPosition();

		bool linkhit = false;
		if(m_selectedlnk)
		{	
			linkhit = isHitChunk<LinkArea>(m_selectedlnk.get(), m_pt);
			if(!linkhit)
			{
				setHovered(m_selectedlnk.get(), false);
				m_selectedlnk.reset();
				invalidate();
			}
		}

		if(!m_selectedlnk)
		{
			std::vector<PLinkArea>::iterator ilink = std::find_if(m_links.begin(), m_links.end(), hovertester<LinkArea>(m_pt, *this));
			if(ilink != m_links.end())
			{
				m_selectedlnk = (*ilink);
				setHovered(m_selectedlnk.get(), true);
				invalidate();
			}
		}

		if(m_selectedtt)
		{	
			bool hit = isHitChunk<TooltipArea>(m_selectedtt.get(), m_pt);
			if(hit)
				return true;
			else
			{
				hideTooltip();
			}
		}

		std::vector<PTooltipArea>::iterator itt = std::find_if(m_tooltips.begin(), m_tooltips.end(), hovertester<TooltipArea>(m_pt, *this));
		if(itt != m_tooltips.end())
		{
			showTooltip(*itt);
		}

		return MarkupBase::onMouseMove();
	}

	bool MarkupText::onMouseButton(EventArgs::MouseButtons btn, EventArgs::ButtonState state)
	{
		if(m_selectedlnk)
		{
			MarkupEventArgs m;
			m.name = "On_MarkupMouseButton";
			m.mbutton = btn;
			m.mstate = state;
			m.id = (unsigned int)m_selectedlnk->id;
			m.type = m_selectedlnk->type.c_str();
			callHandler(&m);
			return m.handled;
		}
		return MarkupBase::onMouseButton(btn, state);
	}

	template<typename T>
	bool MarkupText::isHitChunk(T* p, point& pt)
	{
		if(!p) return false;
		std::vector<ImagePtr>::iterator img = std::find_if(p->maskedimg.begin(), p->maskedimg.end(), hittester<Img>(pt));
		if(img != p->maskedimg.end())
			return true;

		std::vector<TextPtr>::iterator text = std::find_if(p->masked.begin(), p->masked.end(), hittester<Text>(pt));
		if(text != p->masked.end())
			return true;
			
		return false;
	}

	void MarkupText::setHovered(LinkArea* p, bool status)
	{
		std::for_each(p->masked.begin(), p->masked.end(), hoversetter(status));
	}

	void MarkupText::setTooltipHover(TooltipArea* /*p*/)
	{
	}

	void MarkupText::clear()
	{
		m_selectedtt.reset();
		m_selectedlnk.reset();
		MarkupBase::clear();
	}
}