#include "DoubleAttribute.h"

#include <string>  // for allocator, string

#include "control/xml/Attribute.h"  // for XMLAttribute
#include "util/Util.h"              // for writeDouble

DoubleAttribute::DoubleAttribute(const char8_t* name, double value): XMLAttribute(name) { this->value = value; }

DoubleAttribute::~DoubleAttribute() = default;

void DoubleAttribute::writeOut(OutputStream* out) { Util::writeDouble(out, value); }
