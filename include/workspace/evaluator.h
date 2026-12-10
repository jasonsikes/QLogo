#ifndef EVALUATOR_H
#define EVALUATOR_H

//===-- qlogo/evaluator.h - Evaluator class definition -------*- C++ -*-===//
//
// Copyright 2017-2024 Jason Sikes
//
// Redistribution and use in source and binary forms, with or without
// modification, are permitted under the conditions specified in the
// license found in the LICENSE file in the project root.
//
//===----------------------------------------------------------------------===//
///
/// \file
/// This file contains the declarations of the Evaluator class, which
/// handles the evaluation of a list in qlogo.
///
//===----------------------------------------------------------------------===//

#include "compiler_types.h"
#include "datum_ptr.h"

#include <memory>
#include <optional>
#include <vector>

class CallFrame;

/// @brief Continuation for a user-macro call, stored on the suspended caller.
/// @details ucblogo apply pushes macro_return so the callee frame is ordinary.
/// The splice still happens when that continuation receives the procedure's output.
struct MacroReturn
{
    /// @brief The name of the macro that was invoked.
    DatumPtr macroName_;

    /// @brief The caller's source line (this evaluator's starting list).
    DatumPtr callerLine_;

    /// @brief Last body line of the macro, for errors after a tail call left its frame.
    DatumPtr macroLine_;

    /// @brief Snapshot of the caller's outputRequired_ (val_status analog).
    bool outputRequired_ = false;

    /// @brief Snapshot of the caller's demandNothing_.
    bool demandNothing_ = false;

    /// @brief Snapshot of the caller's allowNothing_.
    bool allowNothing_ = false;

    /// @brief True when the call site required a value (didnt_get_output).
    /// @details Set for an argument splice and for OUTPUT / .MAYBEOUTPUT. Not
    /// the same as "the list must contain one expression."
    bool wantsValue_ = false;

    /// @brief True when the macro was an input (accumulate_arg), not a command.
    /// @details The output list must then contain exactly one expression.
    bool isArgument_ = false;

    /// @brief True when the expansion should replace the caller's suspended line.
    /// @details Sequence splice with an empty remainder, including `output mac`.
    bool tailSplice_ = false;
};

/// @brief How a procedure call decides whether its caller requires a value.
/// @details The JIT passes this as an int. The numeric values are the ABI.
enum class OutputRequired : int
{
    /// Command position. A missing value is acceptable.
    AcceptNothing = 0,
    /// The caller requires a value.
    RequireValue = 1,
    /// Tail of a line. Inherit the caller's requirement when this is the procedure's last line.
    InheritIfLastLine = 2,
};

/// @brief The Evaluator object handles the evaluation of a list.
///
/// The evaluator handles the evaluation of a list. It provides support functionality
/// for the list while it is executing.
struct Evaluator
{
    /// @brief The call frame containing this evaluator.
    CallFrame *owningFrame_;

    /// @brief The list to evaluate.
    /// @note May be replaced by ece_chainList when a tail RUN continues in place.
    DatumPtr list_;

    /// @brief The list this evaluator was created for.
    /// @note Unchanged across list chaining; used to advance the procedure body line on pop.
    DatumPtr startingList_;

    /// @brief Instruction line reported if an error is raised while this list runs.
    /// @details Stays the caller's line across a macro splice (replaceRunningList
    /// changes list_ but not this). A nested splice copies the caller's line here.
    DatumPtr errorLine_;

    /// @brief The list to run after the current list has completed.
    DatumPtr listToRunAfterCurrentList_;

    /// @brief Ownership of this list's JIT module for the lifetime of the evaluation.
    /// @note Must outlive any suspended coroutine frame whose resume/destroy point into
    /// that module.
    std::shared_ptr<CompiledText> compiledText_;

    /// @brief The coroutine handle for this evaluation.
    /// @note Execution may resume until this value is nullptr.
    LLVMCoroFrameHeader *handle_ = nullptr;

    /// @brief The return value of this evaluation.
    Datum *retvalToParent_ = Datum::notADatum();

    /// @brief Result of the most recently run sub-list (explicit control: push list, suspend, driver runs it, resume,
    /// pop). Used by getLastEvaluationResult() after a coroutine suspend/resume for RUN/list call.
    DatumPtr retvalFromChild_;

    /// @brief True when accumulate_arg is waiting to use a macro expansion as a value.
    /// @details Set on the caller before the expansion runs. output or stop in
    /// that expansion is "didn't output" to the consumer, not this procedure's output.
    bool argumentSplicePending_ = false;

    /// @brief True when a value from a tail-spliced expansion is this procedure's output.
    /// @details Set for OUTPUT / .MAYBEOUTPUT of a user macro. A datum that
    /// finishes this evaluator becomes FCReturn instead of "You don't say".
    bool acceptValueAsOutput_ = false;

    /// @brief Pending macro_return for a user-macro call this evaluator is waiting on.
    /// @details Set by beginProcedure (or a nested continuation entry) before the
    /// callee frame runs. The callee frame is not marked as a macro.
    std::optional<MacroReturn> macroReturn_;

    /// @brief TRACE indent when this evaluator was created.
    /// @details Restored if the list finishes with an error or its coroutine is
    /// abandoned, so stdTraceBegin without stdTraceEnd cannot leak indent.
    int traceDepthAtEntry_ = 0;

    /// @brief Temporary ownership of Datums created during this evaluation.
    /// @note Compiled code cannot hold DatumPtrs, so watch() stores one here. When
    ///  this Evaluator is destroyed, these DatumPtrs drop and any unreferenced Datum
    ///  is deleted (including the MARK / alertOnDelete_ message). Copying Evaluator
    ///  is still forbidden because of the coroutine handle and JIT module.
    std::vector<DatumPtr> releasePool_;

    // The methods

    /// @brief Constructor.
    /// @param aList The list to evaluate.
    Evaluator(CallFrame *owningFrame, const DatumPtr &aList);

    /// @brief Destructor.
    ~Evaluator();

    /// @brief Begin or resume execution of this list. Will return when execution is complete or suspended.
    /// @param jumpLocation The block number to start execution from when initiating execution.
    /// @return true if execution is complete, false if suspended and expected to resume.
    bool exec(int32_t jumpLocation = 0);

    /// @brief Push the given sublist onto the evaluation stack and prepare it for execution.
    /// @param aList The list to push onto the evaluation stack.
    void pushSublist(Datum *aList);

    /// @brief Abandon a suspended coroutine and evaluate @p aList in its place.
    /// @param aList The list to evaluate instead of the suspended one.
    /// @details Used when a tail-position macro returns instructions. The suspended call
    /// is discarded and @p aList is compiled and run on this same evaluator.
    /// startingList_ and errorLine_ stay the caller's line.
    void replaceRunningList(const DatumPtr &aList);

    /// @brief Set the list to run after the current list has completed.
    /// @param aList The list to run after the current list has completed.
    /// @return Result for this evaluation: error/nothing on failure or empty list;
    ///         nothing when a continuation was scheduled (chained list supplies the real result).
    Datum *runListAfterCurrentList(Datum *aList);

    /// @brief Push the given procedure onto the evaluation stack and prepare it for execution.
    /// @param node The ASTNode of the procedure to push.
    /// @param paramAry The parameters to apply to the procedure.
    /// @param paramCount The number of parameters to apply.
    /// @param outputRequired See OutputRequired.
    void beginProcedure(ASTNode *node, Datum **paramAry, uint32_t paramCount, OutputRequired outputRequired);

    /// @brief Keep @p d alive until this evaluation ends.
    /// @return the given pointer (pass-through).
    /// @details JIT code holds raw Datum addresses. watch() puts a DatumPtr in
    ///  the release pool so the object lives for the rest of this Evaluator.
    ///  The caller of popEvaluator copies retvalToParent_ into a DatumPtr first,
    ///  so a returned value survives after the pool is dropped.
    Datum *watch(Datum *);

    /// @brief Keep @p d alive until this evaluation ends.
    /// @return the given pointer (pass-through).
    Datum *watch(const DatumPtr &);

    /// @brief Returns TRUE if CASEIGNOREDP is TRUE, otherwise FALSE.
    bool varCASEIGNOREDP();

    /// @brief Returns TRUE if ALLOWGETSET is TRUE, otherwise FALSE.
    bool varALLOWGETSET();

    Evaluator() = delete;
    Evaluator(const Evaluator &) = delete;
    Evaluator(Evaluator *) = delete;
    Evaluator(Evaluator &&) = delete;
    Evaluator &operator=(const Evaluator &) = delete;
    Evaluator &operator=(Evaluator &&) = delete;
};

#endif // EVALUATOR_H
