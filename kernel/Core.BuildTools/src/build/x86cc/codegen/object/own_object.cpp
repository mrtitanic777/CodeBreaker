// The code of CodeBreaker's own 16-bit generator (build/codegen16) put into the object file, past Open Watcom's instruction queue.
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
#include "rtclass.h"
#include "feprotos.h"
#include "backrun.hpp"

#include <algorithm>

#include "build/codegen16/names.hpp"

using cb::build::codegen16::Fixup;
using cb::build::codegen16::MachineCode;
using cb::build::codegen16::ObjectName;
using cb::build::codegen16::kFirstLongRoutine;
using cb::build::codegen16::kThisFunction;

namespace {

fix_class class_of( Fixup::Kind kind )
{
    switch( kind ) {
    case Fixup::Kind::Segment: return( F_BASE );
    case Fixup::Kind::FarPointer: return( F_PTR );
    default: return( F_OFFSET );
    }
}

// (the segment registers by their numbers, ES first: codegen16/machine.hpp)
fp_patches patch_of( std::int32_t segment )
{
    switch( segment ) {
    case Fixup::kWaits: return( FPP_WAIT );
    case 8: return( FPP_ES );
    case 9: return( FPP_CS );
    case 10: return( FPP_SS );
    case 11: return( FPP_DS );
    default: return( FPP_NORMAL );
    }
}

void put_label_fixup( BackRun& back, label_handle label, segment_id segid, const Fixup& f )
{
    TellKeepLabel( back, label );
    OutReloc( back, segid, class_of( f.kind ), f.kind == Fixup::Kind::NearCall );
    OutLblPatch( back, label, class_of( f.kind ), static_cast<offset>( f.plus ) );
}

void put_fixup( BackRun& back, cg_sym_handle function, const Fixup& f, const std::vector<ObjectName>& names )
{
    if( f.symbol == kThisFunction ) {
        put_label_fixup( back, FEBack( *back.front, function )->lbl, AskCodeSeg( back ), f );
        return;
    }
    if( f.symbol >= kFirstLongRoutine ) {
        const rt_class routine = static_cast<rt_class>( RT_MSC_Nlmul + ( f.symbol - kFirstLongRoutine ) );
        OutRTImportRel( back, routine, class_of( f.kind ), f.kind == Fixup::Kind::NearCall );
        OutDataShort( back, 0 );
        if( f.kind == Fixup::Kind::FarPointer )
            OutDataShort( back, 0 );
        return;
    }
    const ObjectName& name = names[f.symbol - 1];
    if( name.kind == ObjectName::Kind::DataGroup ) {
        OutReloc( back, AskBackSeg( back ), F_BASE, false );
        OutDataShort( back, 0 );
        return;
    }
    if( name.kind == ObjectName::Kind::Text ) {
        put_label_fixup( back, name.label->lbl, name.segment, f );
        return;
    }
    const cg_sym_handle symbol = static_cast<cg_sym_handle>( name.symbol );
    if( !UseImportForm( back, FEAttr( *back.front, symbol ) ) ) {
        put_label_fixup( back, FEBack( *back.front, symbol )->lbl, FESegID( *back.front, symbol ), f );
        return;
    }
    OutImport( back, symbol, class_of( f.kind ), f.kind == Fixup::Kind::NearCall );
    OutDataShort( back, static_cast<uint_16>( f.kind == Fixup::Kind::Segment ? 0 : f.plus ) );
    if( f.kind == Fixup::Kind::FarPointer )
        OutDataShort( back, 0 );
}

}  // namespace

void write_own_code( BackRun& back, void* function, const MachineCode& code, const std::vector<ObjectName>& names )
{
    const cg_sym_handle self = static_cast<cg_sym_handle>( function );
    FlushQueue( back );
    TellObjNewProc( back, self );
    const segment_id old = ChangeOP( back, AskCodeSeg( back ) );
    TellOptimizerByPassed( back );
    SetUpObj( back, false );
    OutLabel( back, FEBack( *back.front, self )->lbl );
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
        if( f.kind == Fixup::Kind::Emulator ) {     // (its bytes stay as they are)
            // (at once, before anything can end the record of data: a fixup is on bytes of the record before it. With a segment register of its own the
            // instruction has two marks, one byte apart)
            const fp_patches patch = patch_of( f.plus );
            const unsigned marked = patch == FPP_NORMAL || patch == FPP_WAIT ? 2 : 3;
            OutFPPatch( back, patch );
            OutDBytes( back, marked, code.bytes.data() + at );
            at += marked;
            continue;
        }
        put_fixup( back, self, f, names );
        at += f.kind == Fixup::Kind::FarPointer ? 4 : 2;
    }
    plain( code.bytes.size() );
    if( code.bytes.size() % 2 != 0 ) {      // the next function starts at an even address
        const byte nop = 0x90;
        SetUpObj( back, false );
        OutDBytes( back, 1, &nop );
    }
    TellByPassOver( back );
    SetOP( back, old );
}
