/****************************************************************************
*
*                            Open Watcom Project
*
* Copyright (c) 2002-2026 The Open Watcom Contributors. All Rights Reserved.
*    Portions Copyright (c) 1983-2002 Sybase, Inc. All Rights Reserved.
*
*  ========================================================================
*
*    This file contains Original Code and/or Modifications of Original
*    Code as defined in and that are subject to the Sybase Open Watcom
*    Public License version 1.0 (the 'License'). You may not use this file
*    except in compliance with the License. BY USING THIS FILE YOU AGREE TO
*    ALL TERMS AND CONDITIONS OF THE LICENSE. A copy of the License is
*    provided with the Original Code and Modifications, and is also
*    available at www.sybase.com/developer/opensource.
*
*    The Original Code and all software distributed under the License are
*    distributed on an 'AS IS' basis, WITHOUT WARRANTY OF ANY KIND, EITHER
*    EXPRESS OR IMPLIED, AND SYBASE AND ALL CONTRIBUTORS HEREBY DISCLAIM
*    ALL SUCH WARRANTIES, INCLUDING WITHOUT LIMITATION, ANY WARRANTIES OF
*    MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE, QUIET ENJOYMENT OR
*    NON-INFRINGEMENT. Please see the License for the specific language
*    governing rights and limitations under the License.
*
*  ========================================================================
*
* Description:  CALL/JMP processing
*
****************************************************************************/

#include "build/x86masm/base.h"
#include "build/x86masm/asmglob.h"
#include "build/x86masm/asmfixup.h"
#include "build/x86masm/asmeval.h"
#include "build/x86masm/directiv.h"
#include "build/x86masm/asminput.h"
#include "build/x86masm/asmjump.h"
#include "build/x86masm/run.h"

namespace cb_wasm {

/* prototypes */
bool ptr_operator( memtype mem_type, bool fix_mem_type );

extern void             check_assume( asm_sym_handle sym, prefix_reg default_reg );
extern void             find_frame( asm_sym_handle sym );

static int getJumpNegation( asm_token tok, char *buffer )
/*******************************************************/
{
    switch( tok ) {
    case T_JA:      tok = T_JNA;    break;
    case T_JAE:     tok = T_JNAE;   break;
    case T_JB:      tok = T_JNB;    break;
    case T_JBE:     tok = T_JNBE;   break;
    case T_JC:      tok = T_JNC;    break;
    case T_JE:      tok = T_JNE;    break;
    case T_JG:      tok = T_JNG;    break;
    case T_JGE:     tok = T_JNGE;   break;
    case T_JL:      tok = T_JNL;    break;
    case T_JLE:     tok = T_JNLE;   break;
    case T_JNA:     tok = T_JA;     break;
    case T_JNAE:    tok = T_JAE;    break;
    case T_JNB:     tok = T_JB;     break;
    case T_JNBE:    tok = T_JBE;    break;
    case T_JNC:     tok = T_JC;     break;
    case T_JNE:     tok = T_JE;     break;
    case T_JNG:     tok = T_JG;     break;
    case T_JNGE:    tok = T_JGE;    break;
    case T_JNL:     tok = T_JL;     break;
    case T_JNLE:    tok = T_JLE;    break;
    case T_JNO:     tok = T_JO;     break;
    case T_JNP:     tok = T_JP;     break;
    case T_JNS:     tok = T_JS;     break;
    case T_JNZ:     tok = T_JZ;     break;
    case T_JO:      tok = T_JNO;    break;
    case T_JP:      tok = T_JNP;    break;
    case T_JPE:     tok = T_JPO;    break;
    case T_JPO:     tok = T_JPE;    break;
    case T_JS:      tok = T_JNS;    break;
    case T_JZ:      tok = T_JNZ;    break;
    default:
        *buffer = '\0';
        return( 0 );
    }
    return( GetInsString( tok, buffer ) );
}

static void jumpExtend( token_buffer *tokbuf, int far_flag )
/**********************************************************/
{
    token_idx   i;
    unsigned    next_ins_size;
    char        buffer[MAX_LINE_LEN];
    char        *p;

    /* there MUST be a conditional jump instruction in asmbuffer */
    for( i = 0; ; i++ ) {
        if( ( tokbuf->tokens[i].token_class == TC_INSTR )
            && IS_JMP( tokbuf->tokens[i].u.token ) ) {
            break;
        }
    }

    AsmNote( 4, EXTENDING_JUMP );

    p = buffer + getJumpNegation( tokbuf->tokens[i].u.token, buffer );
    if( far_flag ) {
        next_ins_size = ( run().Code->use32 ) ? 7 : 5;
    } else {
        next_ins_size = ( run().Code->use32 ) ? 5 : 3;
    }
    sprintf( buffer + strlen( buffer ), " SHORT $+%d ", next_ins_size + 2 );
    InputQueueLine( buffer );
    if( far_flag ) {
        p = strcpy( buffer, "jmpf " ) + 5;
    } else {
        p = strcpy( buffer, "jmp " ) + 4;
    }
    for( i++; tokbuf->tokens[i].token_class != TC_FINAL; i++ ) {
        switch( tokbuf->tokens[i].token_class ) {
        case TC_NUM:
            p += sprintf( p, "%u", tokbuf->tokens[i].u.value );
            break;
        case TC_OP_SQ_BRACKET:
            *p++ = '[';
            *p = '\0';
            break;
        case TC_CL_SQ_BRACKET:
            *p++ = ']';
            *p = '\0';
            break;
        default:
            p += sprintf( p, "%s", tokbuf->tokens[i].string_ptr );
            break;
        }
    }
    InputQueueLine( buffer );
    return;
}

static void FarCallToNear( token_buffer *tokbuf )
/***********************************************/
{
    token_idx   i;
    char        buffer[MAX_LINE_LEN];
    char        *p;

    /* there MUST be a call instruction in asmbuffer */
    for( i = 0; ; i++ ) {
        if( ( tokbuf->tokens[i].token_class == TC_INSTR )
            && ( tokbuf->tokens[i].u.token == T_CALL ) ) {
            break;
        }
    }
    if( run().Parse_Pass == PASS_2 )
        AsmNote( 4, CALL_FAR_TO_NEAR );
    InputQueueLine( "PUSH CS" );
    if( run().Options.mode & MODE_IDEAL ) {
        p = strcpy( buffer, "CALL NEAR " ) + 10;
    } else {
        p = strcpy( buffer, "CALL NEAR PTR " ) + 14;
    }
    for( i++; tokbuf->tokens[i].token_class != TC_FINAL; i++ ) {
        switch( tokbuf->tokens[i].token_class ) {
        case TC_NUM:
            p += sprintf( p, "%u", tokbuf->tokens[i].u.value );
            break;
        case TC_OP_SQ_BRACKET:
            *p++ = '[';
            *p = '\0';
            break;
        case TC_CL_SQ_BRACKET:
            *p++ = ']';
            *p = '\0';
            break;
        default:
            p += sprintf( p, "%s", tokbuf->tokens[i].string_ptr );
            break;
        }
    }
    InputQueueLine( buffer );
    return;
}

bool jmp( token_buffer *tokbuf, expr_list *opndx, int *flags )
/*
  determine the displacement of jmp;
*/
{
    std::int32_t          addr;
    fixup_types     fixup_type;
    fixup_options   fixup_option;
    enum sym_state  state;
    asm_sym_handle  sym;
    dir_node_handle seg;

    *flags = 0;
    run().Code->data[run().Opnd_Count] = opndx->value;
    sym = opndx->sym;
    if( sym == nullptr ) {
        if( run().Code->info.token == T_CALL ) {
            run().Code->info.token = T_CALLF;
        } else if( run().Code->info.token == T_JMP ) {
            run().Code->info.token = T_JMPF;
        }
        if( run().Code->data[run().Opnd_Count] > USHRT_MAX ) {
            run().Code->info.opnd_type[run().Opnd_Count] = OP_I32;
        } else {
            run().Code->info.opnd_type[run().Opnd_Count] = OP_I16;
        }
        return( RC_OK );
    }

    if( sym->mem_type == MT_ERROR ) {
        AsmError( LABEL_NOT_DEFINED );
        return( RC_ERROR );
    }
    state = sym->state;
    seg = GetSeg( sym );
    if( seg == nullptr || run().CurrSeg == nullptr || run().CurrSeg->seg != seg ) {
        /* jumps to another segment are just like to another file */
        state = SYM_EXTERNAL;
    }

    if( !run().Code->mem_type_fixed ) {
        run().Code->mem_type = MT_EMPTY;
    }
    fixup_option = OPTJ_NONE;
    fixup_type = FIX_RELOFF8;
    switch( state ) {
    case SYM_INTERNAL:
    case SYM_PROC:
        if(  ( run().Code->mem_type == MT_EMPTY || run().Code->mem_type == MT_SHORT
                || run().Code->mem_type == MT_NEAR )
            && sym->mem_type != MT_WORD
            && sym->mem_type != MT_DWORD
            && sym->mem_type != MT_FWORD
            && !IS_JMPCALLF( run().Code->info.token ) ) {
            if( ( run().Code->info.token == T_CALL )
                && ( run().Code->mem_type == MT_EMPTY )
                && ( sym->mem_type == MT_FAR ) ) {
                FarCallToNear( tokbuf );
                *flags = SCRAP_INSTRUCTION;
                return( RC_OK );
            }
            addr = sym->offset;
            addr -= ( AsmCodeAddress + 2 );  // calculate the displacement
            addr += run().Code->data[run().Opnd_Count];
            switch( run().Code->info.token ) {
            case T_JCXZ:
            case T_LOOPW:
            case T_LOOPEW:
            case T_LOOPZW:
            case T_LOOPNEW:
            case T_LOOPNZW:
                if( run().Code->use32 ) {
                    // 1 extra byte for OPNSIZ
                    addr--;
                }
                break;
            case T_JECXZ:
            case T_LOOPD:
            case T_LOOPED:
            case T_LOOPZD:
            case T_LOOPNED:
            case T_LOOPNZD:
                if( !run().Code->use32 ) {
                    // 1 extra byte for OPNSIZ
                    addr--;
                }
                break;
            }
            if( run().Code->info.token == T_CALL && run().Code->mem_type == MT_EMPTY ) {
                run().Code->mem_type = MT_NEAR;
            }
            if( run().Code->mem_type != MT_NEAR && run().Code->info.token != T_CALL
                && ( addr >= SCHAR_MIN && addr <= SCHAR_MAX ) ) {
                run().Code->info.opnd_type[run().Opnd_Count] = OP_I8;
            } else {
                /* near jmp */
                if( run().Code->use32 ) {
                    run().Code->info.opnd_type[run().Opnd_Count] = OP_I32;
                    addr -= 3; // 32 bit displacement
                } else {
                    run().Code->info.opnd_type[run().Opnd_Count] = OP_I16;
                    addr -= 1; // 16 bit displacement
                }
                if( IS_JMP( run().Code->info.token ) ) {
                    switch( run().Code->info.token ) {
                    case T_JMP:
                    case T_JMPF:
                    case T_JCXZ:
                    case T_JECXZ:
                        break;
                    default:
                        // 1 extra byte for opcode ( 0F )
                        addr--;
                        break;
                    }
                }
            }

            /* store the displacement */
            run().Code->data[run().Opnd_Count] = addr;

            switch( run().Code->info.token ) {
            case T_JCXZ:
            case T_JECXZ:
            case T_LOOP:
            case T_LOOPE:
            case T_LOOPNE:
            case T_LOOPNZ:
            case T_LOOPZ:
            case T_LOOPD:
            case T_LOOPED:
            case T_LOOPNED:
            case T_LOOPNZD:
            case T_LOOPZD:
            case T_LOOPW:
            case T_LOOPEW:
            case T_LOOPNEW:
            case T_LOOPNZW:
            case T_LOOPZW:
                if( !run().PhaseError && (run().Code->info.opnd_type[run().Opnd_Count] != OP_I8) ) {
                    AsmError( JUMP_OUT_OF_RANGE );
                    return( RC_ERROR );
                }
                run().Code->info.opnd_type[run().Opnd_Count] = OP_I8;
                break;
            }

            if( (run().Code->info.cpu & P_CPU_MASK) < P_386 && IS_JMP( run().Code->info.token ) ) {
                /* look into jump extension */
                switch( run().Code->info.token ) {
                case T_JMP:
                case T_JMPF:
                    break;
                default:
                    if( run().Code->info.opnd_type[run().Opnd_Count] != OP_I8 ) {
                        if( run().Code->mem_type == MT_EMPTY ) {
                            jumpExtend( tokbuf, 0 );
                            *flags = SCRAP_INSTRUCTION;
                            return( RC_OK );
                        } else if( !run().PhaseError ) {
                            AsmError( JUMP_OUT_OF_RANGE );
                            return( RC_ERROR );
                        }
                    }
                }
            }
            break;
        }
        /* otherwise fall through & get handled like external symbols */
    case SYM_UNDEFINED:
    case SYM_EXTERNAL:

        /* forward ref, or external symbol */
        if( run().Code->mem_type == MT_EMPTY && sym->mem_type != MT_EMPTY ) {
            switch( sym->mem_type ) {
            case MT_FAR:
                if( run().Code->info.token == T_CALL ) {
                    run().Code->info.token = T_CALLF;
                } else if( run().Code->info.token == T_JMP ) {
                    run().Code->info.token = T_JMPF;
                }
                // fall through
            case MT_SHORT:
            case MT_NEAR:
                run().Code->mem_type = sym->mem_type;
                break;
            case MT_PROC:
                if( IS_PROC_FAR() ) {
                    run().Code->mem_type = MT_FAR;
                    if( run().Code->info.token == T_CALL ) {
                        run().Code->info.token = T_CALLF;
                    } else if( run().Code->info.token == T_JMP ) {
                        run().Code->info.token = T_JMPF;
                    }
                } else {
                    run().Code->mem_type = MT_NEAR;
                }
                break;
            case MT_FWORD:
                if( ptr_operator( MT_FWORD, true ) )
                    return( RC_ERROR );
                break;
            default:
                run().Code->mem_type = sym->mem_type;
            }
        }
        if( run().Code->mem_type == MT_FAR ) {
            if( run().Code->info.token == T_CALL ) {
                run().Code->info.token = T_CALLF;
            } else if( run().Code->info.token == T_JMP ) {
                run().Code->info.token = T_JMPF;
            }
        }
        switch( run().Code->info.token ) {
        case T_CALLF:
        case T_JMPF:
            switch( run().Code->mem_type ) {
            case MT_SHORT:
            case MT_NEAR:
                if( run().Opnd_Count == OPND1 && run().Code->mem_type_fixed ) {
                    AsmError( CANNOT_USE_SHORT_OR_NEAR );
                    return( RC_ERROR );
                }
                /* fall through */
            case MT_FAR:
            case MT_EMPTY:
                SET_OPSIZ( run().Code, SymIs32( sym ));
                find_frame( sym );
                if( run().Opnd_Count == OPND2 ) {
                    if( IS_OPSIZ_32( run().Code ) ) {
                        fixup_type = FIX_OFF32;
                        run().Code->info.opnd_type[run().Opnd_Count] = OP_I32;
                    } else {
                        fixup_type = FIX_OFF16;
                        run().Code->info.opnd_type[run().Opnd_Count] = OP_I16;
                    }
                } else {
                    if( IS_OPSIZ_32( run().Code ) ) {
                        fixup_type = FIX_PTR32;
                        run().Code->info.opnd_type[run().Opnd_Count] = OP_J48;
                    } else {
                        fixup_type = FIX_PTR16;
                        run().Code->info.opnd_type[run().Opnd_Count] = OP_J32;
                    }
                }
                break;
            case MT_BYTE:
            case MT_WORD:
            case MT_SBYTE:
            case MT_SWORD:
                AsmError( INVALID_SIZE );
                return( RC_ERROR );
            case MT_DWORD:
            case MT_FWORD:
            case MT_SDWORD:
                *flags = INDIRECT_JUMP;
                return( RC_OK );
            case MT_QWORD:
            case MT_TBYTE:
            case MT_OWORD:
                AsmError( INVALID_SIZE );
                return( RC_ERROR );
            }
            break;
        case T_CALL:
            if( run().Code->mem_type == MT_SHORT ) {
                AsmError( CANNOT_USE_SHORT_WITH_CALL );
                return( RC_ERROR );
            } else if( run().Code->mem_type == MT_EMPTY ) {
                fixup_option = OPTJ_CALL;
                if( run().Code->use32 ) {
                    fixup_type = FIX_RELOFF32;
                    run().Code->info.opnd_type[run().Opnd_Count] = OP_I32;
                } else {
                    fixup_type = FIX_RELOFF16;
                    run().Code->info.opnd_type[run().Opnd_Count] = OP_I16;
                }
                break;
            }
            /* fall through */
        case T_JMP:
            switch( run().Code->mem_type ) {
            case MT_SHORT:
                fixup_option = OPTJ_EXPLICIT;
                fixup_type = FIX_RELOFF8;
                run().Code->info.opnd_type[run().Opnd_Count] = OP_I8;
                break;
            case MT_FAR:
                AsmError( SYNTAX_ERROR );
                break;
            case MT_EMPTY:
                // forward reference
                // inline assembler jmp default distance is near
                // stand-alone assembler jmp default distance is short
                fixup_option = OPTJ_NONE;
                /* guess short if JMP, we will expand later if needed */
                fixup_type = FIX_RELOFF8;
                run().Code->info.opnd_type[run().Opnd_Count] = OP_I8;
                break;
            case MT_NEAR:
                fixup_option = OPTJ_EXPLICIT;
                if( run().Code->use32 ) {
                    fixup_type = FIX_RELOFF32;
                    run().Code->info.opnd_type[run().Opnd_Count] = OP_I32;
                } else {
                    fixup_type = FIX_RELOFF16;
                    run().Code->info.opnd_type[run().Opnd_Count] = OP_I16;
                }
                break;
            case MT_DWORD:
            case MT_WORD:
            case MT_SDWORD:
            case MT_SWORD:
                *flags = INDIRECT_JUMP;
                return( RC_OK );
            case MT_SBYTE:
            case MT_BYTE:
            case MT_FWORD:
            case MT_QWORD:
            case MT_TBYTE:
            case MT_OWORD:
                AsmError( INVALID_SIZE );
                return( RC_ERROR );
            }
//            check_assume( sym, PREFIX_EMPTY );
            break;
        case T_JCXZ:
        case T_JECXZ:
            // JCXZ and JECXZ always require SHORT label
        case T_LOOP:
        case T_LOOPE:
        case T_LOOPNE:
        case T_LOOPNZ:
        case T_LOOPZ:
        case T_LOOPD:
        case T_LOOPED:
        case T_LOOPNED:
        case T_LOOPNZD:
        case T_LOOPZD:
        case T_LOOPW:
        case T_LOOPEW:
        case T_LOOPNEW:
        case T_LOOPNZW:
        case T_LOOPZW:
            if( ( run().Code->mem_type != MT_EMPTY ) &&
                ( run().Code->mem_type != MT_SHORT ) &&
                ( (run().Options.mode & MODE_IDEAL) == 0 ) ) {
                AsmError( ONLY_SHORT_DISPLACEMENT_IS_ALLOWED );
                return( RC_ERROR );
            }
            run().Code->info.opnd_type[run().Opnd_Count] = OP_I8;
            fixup_option = OPTJ_EXPLICIT;
            fixup_type = FIX_RELOFF8;
            break;
        default:
            if( (run().Code->info.cpu & P_CPU_MASK) >= P_386 ) {
                switch( run().Code->mem_type ) {
                case MT_SHORT:
                    fixup_option = OPTJ_EXPLICIT;
                    fixup_type = FIX_RELOFF8;
                    run().Code->info.opnd_type[run().Opnd_Count] = OP_I8;
                    break;
                case MT_EMPTY:
                    // forward reference
                    // inline assembler default distance is near
                    // stand-alone assembler default distance is short
                    fixup_option = OPTJ_JXX;
                    fixup_type = FIX_RELOFF8;
                    run().Code->info.opnd_type[run().Opnd_Count] = OP_I8;
                    break;
                case MT_NEAR:
                    fixup_option = OPTJ_EXPLICIT;
                    if( run().Code->use32 ) {
                        fixup_type = FIX_RELOFF32;
                        run().Code->info.opnd_type[run().Opnd_Count] = OP_I32;
                    } else {
                        fixup_type = FIX_RELOFF16;
                        run().Code->info.opnd_type[run().Opnd_Count] = OP_I16;
                    }
                    break;
                case MT_FAR:
                    jumpExtend( tokbuf, 1 );
                    *flags = SCRAP_INSTRUCTION;
                    return( RC_OK );
                default:
                    AsmError( ONLY_SHORT_AND_NEAR_DISPLACEMENT_IS_ALLOWED );
                    return( RC_ERROR );
                }
            } else {
                // the only mode in 8086, 80186, 80286 is
                // Jxx SHORT
                switch( run().Code->mem_type ) {
                case MT_EMPTY:
                    fixup_option = OPTJ_EXTEND;
                    fixup_type = FIX_RELOFF8;
                    run().Code->info.opnd_type[run().Opnd_Count] = OP_I8;
                    break;
                case MT_SHORT:
                    fixup_option = OPTJ_EXPLICIT;
                    fixup_type = FIX_RELOFF8;
                    run().Code->info.opnd_type[run().Opnd_Count] = OP_I8;
                    break;
                default:
                    AsmError( ONLY_SHORT_DISPLACEMENT_IS_ALLOWED );
                    return( RC_ERROR );
                }
            }
        }
        AddFixup( sym, fixup_type, fixup_option );
        break;
    default: /* SYM_STACK */
        AsmError( NO_JUMP_TO_AUTO );
        return( RC_ERROR );
    }
    return( RC_OK );
}

bool ptr_operator( memtype mem_type, bool fix_mem_type )
/******************************************************/
/*
  determine what should be done with SHORT, NEAR, FAR, BYTE, WORD, DWORD, PTR
  operator;
*/
{
    /* new idea:
     * when we get a near/far/dword/etc, just set distance / mem_type
     * operator will be called again with PTR, then we set the opsiz, etc.
     */

    if( run().Code->info.token == T_LEA )
        return( RC_OK );
    if( run().Code->info.token == T_SMSW )
        return( RC_OK );
    if( mem_type == MT_PTR ) {
        /* finish deciding what type to make the inst NOW
         * ie: decide size overrides etc.
         */
        if( run().Code->use32 && MEM_TYPE( run().Code->mem_type, WORD ) ) {
            // if we are in use32 mode, we have to add OPSIZ prefix for
            // most of the 386 instructions ( except MOVSX and MOVZX )
            // when we find WORD PTR

            if( !IS_BRANCH( run().Code->info.token ) ) {
                if( run().Code->info.opnd_type[OPND1] == OP_MMX ) {
                /* JBS 2001/02/19
                no WORD operands for MMX instructions, only 64-bit or 128-bit
                so no WORD override needed
                    */
                } else {
                    switch( run().Code->info.token ) {
                    case T_MOVSX:
                    case T_MOVZX:
                        break;
                    default:
                        SET_OPSIZ_ON( run().Code );
                        break;
                    }
                }
            }

        } else if( !run().Code->use32 && MEM_TYPE( run().Code->mem_type, DWORD ) ) {

            /* if we are not in use32 mode, we have to add OPSIZ
             * when we find DWORD PTR
             * unless we have a LXS ins.
             * which moves a DWORD ptr into SR:word reg
             * fixme  - can this be done by breaking up the LXS instructions in
             *          asmins.h, and then putting F_32 or F_16 to append
             *      opsize bytes when necessary ?
             */
            if( !IS_BRANCH( run().Code->info.token ) ) {

                if( run().Code->info.opnd_type[OPND1] == OP_MMX ) {
                    /* JBS 2001/02/19
                       no WORD operands for MMX instructions, only 64-bit or 128-bit
                       so no DWORD override needed
                     */
                } else {
                    switch( run().Code->info.token ) {
                    case T_LDS:
                    case T_LES:
                    case T_LFS:
                    case T_LGS:
                    case T_LSS:
                        /* in these cases, opsize does NOT need to be changed  */
                        break;
                    default:
                        // OPSIZ prefix
                        SET_OPSIZ_ON( run().Code );
                    }
                }
            }
        }
    } else {
        if( ( mem_type != MT_EMPTY ) && !run().Code->mem_type_fixed ) {
            if( mem_type != MT_STRUCT ) {
                run().Code->mem_type = mem_type;
                if( fix_mem_type ) {
                    run().Code->mem_type_fixed = true;
                    if( mem_type == MT_FAR ) {
                        if( run().Code->info.token == T_CALL ) {
                            run().Code->info.token = T_CALLF;
                        } else if( run().Code->info.token == T_JMP ) {
                            run().Code->info.token = T_JMPF;
                        }
                    }
                }

            }
        }
    }
    return( RC_OK );
}

}  // namespace cb_wasm
