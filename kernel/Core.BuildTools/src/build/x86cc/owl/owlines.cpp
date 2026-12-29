// The line numbers of a function in a COFF object. (Open Watcom's own file for them did not come with its library.)
#include "owlpriv.h"
#include "backrun.hpp"

#include <cstring>

namespace {

// (an address, or for the first of a function the index of its symbol; then the line, counted from the function's first)
void put( BackRun& back, owl_section_handle section, uint_32 at, unsigned line )
{
    char bytes[6];
    const uint_16 short_line = static_cast<uint_16>( line );
    std::memcpy( bytes, &at, 4 );
    std::memcpy( bytes + 4, &short_line, 2 );
    OWLBufferWrite( back, section->linenum_buffer, bytes, sizeof( bytes ) );
    ++section->num_linenums;
}

}  // namespace

void OWLFunctionLines( BackRun& back, owl_section_handle section, owl_symbol_handle symbol, owl_offset end, unsigned first, unsigned last, const std::vector<std::pair<owl_offset, unsigned>>& lines )
{
    if( symbol->x.func != NULL ) return;
    if( section->linenum_buffer == NULL ) section->linenum_buffer = OWLBufferInit( back, section->file );
    owl_func_info* info = static_cast<owl_func_info*>( ClientAlloc( back, section->file, sizeof( owl_func_info ) ) );
    info->start = symbol->offset;
    info->end = end;
    info->first_line = static_cast<owl_line_num>( first );
    info->last_line = static_cast<owl_line_num>( last );
    info->linenum_offset = OWLBufferTell( section->linenum_buffer );
    info->num_lines = static_cast<owl_line_num>( lines.size() + 1 );
    info->head = NULL;
    info->lnk = &info->head;
    symbol->x.func = info;
    put( back, section, 0, 0 );
    for( const auto& [at, line] : lines )
        if( line > first ) put( back, section, at, line - first );
        else --info->num_lines;
}
