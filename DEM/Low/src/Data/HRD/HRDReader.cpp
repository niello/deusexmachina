#include "HRDReader.h"

namespace DEM::HRD
{

bool Check(CReader<> Reader)
{
	while (Reader.SkipKey() && Reader.SkipAndCheck());
	return Reader.IsValid();
}
//---------------------------------------------------------------------

}
