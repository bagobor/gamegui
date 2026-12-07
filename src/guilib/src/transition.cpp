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

	const float kPi = 3.14159265358979f;

	// The "out" form of each shape, t in (0, 1): Robert Penner's equations
	// and a damped spring. Every other direction is made from it.
	float shapeOut(Easing::Shape shape, float t)
	{
		const float u = 1.f - t;
		switch (shape)
		{
		case Easing::Sine: return std::sin(t * kPi * 0.5f);
		case Easing::Quad: return 1.f - u * u;
		case Easing::Cubic: return 1.f - u * u * u;
		case Easing::Quart: return 1.f - u * u * u * u;
		case Easing::Quint: return 1.f - u * u * u * u * u;
		case Easing::Expo: return 1.f - std::pow(2.f, -10.f * t);
		case Easing::Circ: return std::sqrt(1.f - u * u);
		case Easing::Back:
		{
			const float c1 = 1.70158f, c3 = c1 + 1.f;
			return 1.f - c3 * u * u * u + c1 * u * u;
		}
		case Easing::Elastic:
		{
			const float period = 0.3f;
			return std::pow(2.f, -10.f * t) * std::sin((t - period * 0.25f) * (2.f * kPi) / period) + 1.f;
		}
		case Easing::Bounce:
		{
			const float n = 7.5625f, d = 2.75f;
			if (t < 1.f / d) return n * t * t;
			if (t < 2.f / d) { t -= 1.5f / d; return n * t * t + 0.75f; }
			if (t < 2.5f / d) { t -= 2.25f / d; return n * t * t + 0.9375f; }
			t -= 2.625f / d;
			return n * t * t + 0.984375f;
		}
		case Easing::Spring: return 1.f - std::exp(-7.f * t) * std::cos(4.f * kPi * t) * u;
		}
		return t;
	}

	// 0 at 0 and 1 at 1, whatever the formula rounds to
	float shapeOutEnds(Easing::Shape shape, float t)
	{
		return t <= 0.f ? 0.f : (t >= 1.f ? 1.f : shapeOut(shape, t));
	}

	float shapeIn(Easing::Shape shape, float t)
	{
		return 1.f - shapeOutEnds(shape, 1.f - t);
	}

	float shapeAt(Easing::Shape shape, Easing::Direction direction, float t)
	{
		switch (direction)
		{
		case Easing::In: return shapeIn(shape, t);
		case Easing::Out: return shapeOutEnds(shape, t);
		case Easing::InOut:
			return t < 0.5f ? 0.5f * shapeIn(shape, 2.f * t) : 0.5f + 0.5f * shapeOutEnds(shape, 2.f * t - 1.f);
		case Easing::OutIn:
			return t < 0.5f ? 0.5f * shapeOutEnds(shape, 2.f * t) : 0.5f + 0.5f * shapeIn(shape, 2.f * t - 1.f);
		}
		return t;
	}

	const char* const kShapeNames[] = { "sine", "quad", "cubic", "quart", "quint", "expo", "circ", "back", "elastic", "bounce", "spring" };
	const char* const kDirectionNames[] = { "in", "out", "in-out", "out-in" };

	// "quad-out", "elastic-in-out": lower case, trimmed
	bool parseShaped(const std::string& s, Easing& out)
	{
		const size_t dash = s.find('-');
		if (dash == std::string::npos)
			return false;
		const std::string shape = s.substr(0, dash), direction = s.substr(dash + 1);
		for (int i = 0; i < 11; ++i)
		{
			if (shape != kShapeNames[i])
				continue;
			for (int d = 0; d < 4; ++d)
			{
				if (direction == kDirectionNames[d])
				{
					out = Easing::shaped((Easing::Shape)i, (Easing::Direction)d);
					return true;
				}
			}
		}
		return false;
	}

	// "steps(n)", n a whole number in 1..1000: lower case, trimmed
	bool parseSteps(const std::string& s, Easing& out)
	{
		const char* p = s.c_str() + 6;	// past "steps("
		while (*p == ' ' || *p == '\t')
			++p;
		if (*p < '0' || *p > '9')
			return false;
		long n = 0;
		for (; *p >= '0' && *p <= '9'; ++p)
		{
			n = n * 10 + (*p - '0');
			if (n > 1000)
				return false;
		}
		while (*p == ' ' || *p == '\t')
			++p;
		if (p[0] != ')' || p[1] != 0 || n < 1)
			return false;
		out = Easing::steps((int)n);
		return true;
	}
}

Easing Easing::steps(int n)
{
	Easing e;
	e.type = Steps;
	e.stepCount = n < 1 ? 1 : (n > 1000 ? 1000 : n);
	return e;
}

Easing Easing::shaped(Shape s, Direction d)
{
	Easing e;
	e.type = Shaped;
	e.shape = s;
	e.direction = d;
	return e;
}

Easing Easing::custom(float (*f)(float))
{
	Easing e;
	if (f)
	{
		e.type = Function;
		e.function = f;
	}
	return e;
}

bool Easing::monotonic() const
{
	switch (type)
	{
	case Steps: return true;
	case Function: return false;
	case Shaped: return shape < Back;
	// with all four control values in [0, 1] neither coordinate turns back
	default: return y1 >= 0.f && y1 <= 1.f && y2 >= 0.f && y2 <= 1.f;
	}
}

bool Easing::operator==(const Easing& o) const
{
	if (type != o.type)
		return false;
	switch (type)
	{
	case Steps: return stepCount == o.stepCount;
	case Function: return function == o.function;
	case Shaped: return shape == o.shape && direction == o.direction;
	default: return x1 == o.x1 && y1 == o.y1 && x2 == o.x2 && y2 == o.y2;
	}
}

float Easing::operator()(float p) const
{
	p = clamp01(p);
	if (type == Function)
		return function ? function(p) : p;
	if (p <= 0.f || p >= 1.f)
		return p;
	if (type == Steps)
		return std::floor(p * (float)stepCount) / (float)stepCount;
	if (type == Shaped)
		return shapeAt(shape, direction, p);
	// control points on the diagonal: y is x all the way, and no search
	if (x1 == y1 && x2 == y2)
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
	// halving finds the time on a curve that only rises; a Bezier is
	// searched as before, whatever its y values
	if (type != Bezier && !monotonic())
		return v;
	if (type == Bezier && x1 == y1 && x2 == y2)
		return v;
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
		{ "overshoot", Easing::shaped(Easing::Back, Easing::Out) },
	};
	for (const Named& n : named)
	{
		if (s == n.name)
		{
			out = n.e;
			return true;
		}
	}
	if (s.compare(0, 6, "steps(") == 0)
		return parseSteps(s, out);

	const std::string fn = "cubic-bezier(";
	if (s.compare(0, fn.size(), fn) != 0 && s[0] >= 'a' && s[0] <= 'z')
		return parseShaped(s, out);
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
