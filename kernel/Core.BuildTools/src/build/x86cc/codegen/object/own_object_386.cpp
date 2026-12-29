// The code of CodeBreaker's own 32-bit generator (build/codegen32) put into the object file, past Open Watcom's instruction queue.
#include "_cgstd.h"
#include "coderep.h"
#include "system.h"
#include "cgauxcc.h"
#include "cgauxinf.h"
#include "x86objd.h"
#include "data.h"
#include "utils.h"
#include "objout.h"
#include "objio.h"
#include "optmain.h"
#include "opttell.h"
#include "x86obj.h"
#include "x86data.h"
#include "feprotos.h"
#include "backrun.hpp"

#include <algorithm>

#include "build/codegen32/names.hpp"

using cb::build::codegen16::Fixup;
using cb::build::codegen16::MachineCode;
using cb::build::codegen16::kThisFunction;
using cb::build::codegen32::ObjectName;

namespace {

void put_label_fixup( BackRun& back, label_handle label, segment_id segid, const Fixup& f )
{
    TellKeepLabel( back, label );
    if( f.kind == Fixup::Kind::Segment ) {
        OutReloc( back, segid, F_BASE, false );
        OutDataShort( back, 0 );
        return;
    }
    OutReloc( back, segid, F_OFFSET, f.kind == Fixup::Kind::NearCall );
    OutLblPatch( back, label, F_OFFSET, static_cast<offset>( f.plus ) );
}

void put_fixup( BackRun& back, cg_sym_handle function, const Fixup& f, const std::vector<ObjectName>& names )
{
    if( f.symbol == kThisFunction ) {
        put_label_fixup( back, FEBack( *back.front, function )->lbl, AskCodeSeg( back ), f );
        return;
    }
    const ObjectName& name = names[f.symbol - 1];
    if( name.kind == ObjectName::Kind::Text ) {
        put_label_fixup( back, name.label->lbl, static_cast<segment_id>( name.segment ), f );
        return;
    }
    const cg_sym_handle symbol = static_cast<cg_sym_handle>( name.symbol );
    if( name.kind == ObjectName::Kind::Thread ) {
        OutImport( back, symbol, F_OFFSET | F_TLS, false );
        OutDataLong( back, static_cast<uint_32>( f.plus ) );
        return;
    }
    if( !UseImportForm( back, FEAttr( *back.front, symbol ) ) ) {
        put_label_fixup( back, FEBack( *back.front, symbol )->lbl, FESegID( *back.front, symbol ), f );
        return;
    }
    if( f.kind == Fixup::Kind::Segment ) {
        OutImport( back, symbol, F_BASE, false );
        OutDataShort( back, 0 );
        return;
    }
    OutImport( back, symbol, F_OFFSET, f.kind == Fixup::Kind::NearCall );
    OutDataLong( back, static_cast<uint_32>( f.plus ) );
}

}  // namespace

unsigned write_own_code( BackRun& back, void* function, const MachineCode& code, const std::vector<ObjectName>& names )
{
    const cg_sym_handle self = static_cast<cg_sym_handle>( function );
    FlushQueue( back );
    TellObjNewProc( back, self );
    const segment_id old = ChangeOP( back, AskCodeSeg( back ) );
    TellOptimizerByPassed( back );
    SetUpObj( back, false );
    OutLabel( back, FEBack( *back.front, self )->lbl );
    const unsigned start = static_cast<unsigned>( AskLocation( back ) );
    std::vector<Fixup> fixups = code.fixups;
    std::sort( fixups.begin(), fixups.end(), []( const Fixup& a, const Fixup& b ) { return( a.at < b.at ); } );
    std::size_t at = 0;
    const auto plain = [&]( std::size_t to ) {
        while( at < to ) {
            const std::size_t some = std::min<std::size_t>( to - at, 64 );
            SetUpObj( back, false );
            OutDBytes( back, static_cast<unsigned>( some ), code.bytes.data() + at );
            at += some;
        }
    };
    for( const Fixup& f : fixups ) {
        plain( f.at );
        SetUpObj( back, false );
        put_fixup( back, self, f, names );
        at += f.kind == Fixup::Kind::Segment ? 2 : 4;
    }
    plain( code.bytes.size() );
    // the next function starts at an address in sixteens (/O2), or behind this one (/O1)
    const std::size_t even = IsTargetModel( back, CGSW_X86_MSVC_SIZE ) ? 1 : IsModel( back, CGSW_GEN_NO_OPTIMIZATION ) ? 4 : 16;
    for( std::size_t n = code.bytes.size(); n % even != 0; ++n ) {
        const byte nop = 0x90;
        SetUpObj( back, false );
        OutDBytes( back, 1, &nop );
    }
    TellByPassOver( back );
    SetOP( back, old );
    return( start );
}
