#include "stdafx.h"

#include "transition.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace gui
{

namespace
{
	// one coordinate of the curve at parameter t, whose ends are 0 and 1
	float bezier(float a, float b, float t)
	{
		const float u = 1.f - t;
		return 3.f * u * u * t * a + 3.f * u * t * t * b + t * t * t;
	}

	float clamp01(float v)
	{
		// NaN comes out as 0
		return v > 0.f ? (v < 1.f ? v : 1.f) : 0.f;
	}
}

float Easing::operator()(float p) const
{
	p = clamp01(p);
	if (p <= 0.f || p >= 1.f)
		return p;
	// x rises with t when x1 and x2 lie in [0, 1]: find the t for p by
	// halving, which cannot fail on any curve parse() lets through
	float lo = 0.f, hi = 1.f;
	for (int i = 0; i < 32; ++i)
	{
		const float mid = 0.5f * (lo + hi);
		if (bezier(x1, x2, mid) < p)
			lo = mid;
		else
			hi = mid;
	}
	return bezier(y1, y2, 0.5f * (lo + hi));
}

float Easing::inverse(float v) const
{
	v = clamp01(v);
	float lo = 0.f, hi = 1.f;
	for (int i = 0; i < 32; ++i)
	{
		const float mid = 0.5f * (lo + hi);
		if ((*this)(mid) < v)
			lo = mid;
		else
			hi = mid;
	}
	return 0.5f * (lo + hi);
}

bool Easing::parse(const std::string& text, Easing& out)
{
	std::string s;
	for (char c : text)
		s += (char)std::tolower((unsigned char)c);
	const size_t b = s.find_first_not_of(" \t\r\n");
	if (b == std::string::npos)
		return false;
	s = s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);

	struct Named { const char* name; Easing e; };
	static const Named named[] = {
		{ "linear", Easing::linear() },
		{ "standard", Easing::standard() },
		{ "ease", Easing(0.25f, 0.1f, 0.25f, 1.f) },
		{ "ease-in", Easing(0.42f, 0.f, 1.f, 1.f) },
		{ "ease-out", Easing(0.f, 0.f, 0.58f, 1.f) },
		{ "ease-in-out", Easing(0.42f, 0.f, 0.58f, 1.f) },
	};
	for (const Named& n : named)
	{
		if (s == n.name)
		{
			out = n.e;
			return true;
		}
	}

	const std::string fn = "cubic-bezier(";
	if (s.compare(0, fn.size(), fn) == 0)
	{
		if (s.back() != ')')
			return false;
		s = s.substr(fn.size(), s.size() - fn.size() - 1);
	}
	for (char& c : s)
		if (c == ',') c = ' ';

	float v[4];
	const char* p = s.c_str();
	for (int i = 0; i < 4; ++i)
	{
		char* end = nullptr;
		v[i] = std::strtof(p, &end);
		if (end == p || !std::isfinite(v[i]))
			return false;
		p = end;
	}
	while (*p == ' ' || *p == '\t')
		++p;
	if (*p)
		return false;
	if (v[0] < 0.f || v[0] > 1.f || v[2] < 0.f || v[2] > 1.f)
		return false;
	out = Easing(v[0], v[1], v[2], v[3]);
	return true;
}

void StateTransition::setDuration(float seconds)
{
	m_duration = seconds > 0.f && std::isfinite(seconds) ? seconds : 0.f;
	if (m_duration == 0.f)
		finish();
}

bool StateTransition::parseDuration(const char* text, float& out)
{
	if (!text)
		return false;
	char* end = nullptr;
	const float seconds = std::strtof(text, &end);
	if (end == text)
		return false;
	while (*end == ' ' || *end == '\t')
		++end;
	if (*end || !(seconds >= 0.f && seconds < 60.f))
		return false;
	out = seconds;
	return true;
}

bool StateTransition::change(int current, int to)
{
	if (m_duration <= 0.f)
	{
		m_from = m_to = to;
		m_progress = 1.f;
		return false;
	}

	if (isRunning())
	{
		if (to == m_to)
			return true;
		if (to == m_from)
		{
			// back the way it came, from where it is now
			const float w = weight();
			std::swap(m_from, m_to);
			m_progress = m_easing.inverse(1.f - w);
			if (!isRunning())
				finish();
			return isRunning();
		}
		// somewhere new: from whichever of the two shows more
		m_from = weight() < 0.5f ? m_from : m_to;
	}
	else
	{
		m_from = current;
	}

	m_to = to;
	m_progress = 0.f;
	if (m_from == m_to)
	{
		m_progress = 1.f;
		return false;
	}
	return true;
}

bool StateTransition::advance(float delta)
{
	if (!isRunning())
		return false;
	if (delta > 0.f)
		m_progress += delta / m_duration;
	if (!(m_progress < 1.f))
	{
		finish();
		return false;
	}
	return true;
}

void StateTransition::finish()
{
	m_progress = 1.f;
	m_from = m_to;
}

float StateTransition::weight() const
{
	if (!isRunning())
		return 1.f;
	return clamp01(m_easing(m_progress));
}

}
