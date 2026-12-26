#pragma once
#include <string>
#include <string_view>

// Error messages in the format of a compiler, Visual Studio opens the place by a double click on them:
//
//	Items.hrd(12,14): error: 'Hero' is not a value, strings need quotes
//		    Name = Hero
//		           ^

namespace DEM::HRD
{

// Offset is a position in the text, e.g. from CReader
std::string FormatError(std::string_view FileName, std::string_view Text, size_t Offset, std::string_view Message);

// Finds the first syntax error and tells what is wrong. Returns an empty string for a valid text.
// It is a separate slow parser, to be used only when the reader or the index has failed.
std::string DescribeError(std::string_view FileName, std::string_view Text);

}
