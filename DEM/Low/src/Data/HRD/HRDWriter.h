#pragma once
#include <string>

namespace DEM::HRD
{

// Strings must be valid UTF-8, the writer doesn't check them
class CWriter
{
protected:

	std::string _Text;
	std::string _ClosingBrackets;
	uint32_t    _VectorSize = 0;
	bool        _HasKey = false;

	void NewLine();
	void BeginValue(bool Composite = false);
	void Begin(char Open, char Close);
	void End(char Close);
	void Quoted(std::string_view Value, char Quote);

public:

	void Key(std::string_view Name);

	void Null();
	void Bool(bool Value);
	template<std::integral T> void Integer(T Value);
	template<std::floating_point T> void Real(T Value);
	void String(std::string_view Value);
	void SingleQuotedString(std::string_view Value);

	void BeginObject() { Begin('{', '}'); }
	void EndObject() { End('}'); }
	void BeginArray() { Begin('[', ']'); }
	void EndArray() { End(']'); }
	void BeginVector() { Begin('(', ')'); }
	void EndVector() { End(')'); }

	std::string Finish();
};

}
