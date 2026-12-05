#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

// Name transformation for the mass-rename dialog, kept free of widgets and
// filesystem access so the rules can be tested directly.
//
// The last dot starts the extension, except for dotfiles and names ending in a
// dot: ".bashrc" is all stem, not an invisible base name plus a "bashrc"
// extension. Whether the extension is kept is the caller's choice.
namespace RenameBatch {

struct Options
{
    QString find;
    QString replace;
    QString prefix;
    QString suffix;
    bool keepExtension = true;
    bool numbering = false;
    int startNumber = 1;
};

struct Plan
{
    QStringList currentNames;
    QStringList newNames;
    QVector<bool> duplicate; // newNames[i] repeats an earlier proposed name
    QVector<bool> unchanged; // newNames[i] equals currentNames[i]
    QVector<bool> invalid;   // newNames[i] is not a safe file name

    int renameCount() const;
};

Plan plan(const QStringList &names, const Options &options);

// The batch checked against the folder before anything is renamed.
struct Check
{
    bool ok = true;
    QString reason;     // the first reason the whole batch cannot be applied
    QVector<int> order; // indices into newNames, dependencies first
};

// Refuses the whole batch when one new name is unsafe, two files would get the
// same name, or a target already exists and is not itself being renamed. Names
// that only move apart (a shift down, for instance) are ordered so no target is
// occupied when its rename runs; a genuine swap is refused because it cannot be
// done without a temporary name.
Check check(const Plan &plan, const QStringList &existingNames);

struct Outcome
{
    bool ok = false;
    int renamed = 0;
    QString error;
};

using RenameFn = std::function<bool(const QString &sourceUri, const QString &newName,
                                    QString *newUri, QString *error)>;

// Applies the batch in `check.order`. A rename that fails puts the ones that
// already ran back, newest first, so a failure never leaves the folder half
// renamed; `error` names the failure and how many changes were undone.
Outcome run(const QStringList &sourceUris, const Plan &plan, const Check &check,
            const RenameFn &rename);

} // namespace RenameBatch
