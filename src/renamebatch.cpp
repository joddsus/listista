#include "pathsafety.h"
#include "renamebatch.h"

#include <QHash>
#include <QSet>

namespace RenameBatch {

namespace {

bool isDotOnly(const QString &text)
{
    for (const QChar ch : text) {
        if (ch != QLatin1Char('.'))
            return false;
    }
    return true;
}

void splitLeafName(const QString &name, QString *stem, QString *extension)
{
    const qsizetype dot = name.lastIndexOf(QLatin1Char('.'));
    // A leading dot marks a hidden file, and a trailing dot is part of the
    // name; neither starts an extension. The same goes for a name that starts
    // with several dots, such as "..foo": it is hidden, not an empty stem
    // plus the "foo" extension.
    if (dot <= 0 || dot == name.size() - 1 || isDotOnly(name.left(dot))) {
        *stem = name;
        extension->clear();
        return;
    }

    *stem = name.left(dot);
    *extension = name.mid(dot + 1);
}

} // namespace

Plan plan(const QStringList &names, const Options &options)
{
    Plan result;
    result.currentNames = names;
    result.newNames.reserve(names.size());
    result.duplicate.fill(false, names.size());
    result.unchanged.fill(false, names.size());
    result.invalid.fill(false, names.size());

    QSet<QString> seen;
    for (qsizetype i = 0; i < names.size(); ++i) {
        QString stem;
        QString extension;
        splitLeafName(names.at(i), &stem, &extension);

        if (!options.find.isEmpty())
            stem.replace(options.find, options.replace);
        if (!options.prefix.isEmpty())
            stem.prepend(options.prefix);
        if (!options.suffix.isEmpty())
            stem.append(options.suffix);
        if (options.numbering)
            stem += QString::number(options.startNumber + i);

        QString newName = stem;
        if (options.keepExtension && !extension.isEmpty())
            newName += QLatin1Char('.') + extension;
        if (newName.isEmpty())
            newName = names.at(i);

        result.newNames.append(newName);
        result.duplicate[i] = seen.contains(newName);
        result.unchanged[i] = (newName == names.at(i));
        result.invalid[i] = !PathSafety::isSafePathComponent(newName);
        seen.insert(newName);
    }

    return result;
}

int Plan::renameCount() const
{
    int count = 0;
    for (const bool kept : unchanged) {
        if (!kept)
            ++count;
    }
    return count;
}

Check check(const Plan &plan, const QStringList &existingNames)
{
    Check result;
    const QSet<QString> existing(existingNames.begin(), existingNames.end());

    QVector<int> pending;
    for (int i = 0; i < plan.newNames.size(); ++i) {
        if (i < plan.unchanged.size() && plan.unchanged.at(i))
            continue;
        if (i < plan.invalid.size() && plan.invalid.at(i)) {
            result.ok = false;
            result.reason = QStringLiteral("Unsafe name: %1").arg(plan.newNames.at(i));
            return result;
        }
        pending.append(i);
    }

    // One file would overwrite the other, and which one wins would depend
    // on the order the folder happens to list them in. A set keeps the check
    // linear; comparing every pair made a 30,000-file batch take seconds.
    QSet<QString> proposed;
    proposed.reserve(pending.size());
    for (const int index : pending) {
        const QString &target = plan.newNames.at(index);
        if (proposed.contains(target)) {
            result.ok = false;
            result.reason = QStringLiteral("Two files would be renamed to “%1”.").arg(target);
            return result;
        }
        proposed.insert(target);
    }

    QSet<QString> pendingNames; // the current names of the renamed files
    for (const int index : pending)
        pendingNames.insert(plan.currentNames.at(index));

    QHash<QString, int> occupied; // a file's current name -> its index
    for (const int index : pending)
        occupied.insert(plan.currentNames.at(index), index);

    // Rename the files whose target is still free; a file whose target is
    // another file's current name has to wait for that file to move away.
    QVector<int> remaining = pending;
    while (!remaining.isEmpty()) {
        bool progressed = false;
        for (int k = 0; k < remaining.size(); ++k) {
            const int index = remaining.at(k);
            const QString target = plan.newNames.at(index);
            // A target that exists and is not being renamed away would have
            // to be overwritten, so the whole batch is refused.
            if (existing.contains(target) && !pendingNames.contains(target)) {
                result.ok = false;
                result.reason = QStringLiteral("“%1” already exists.").arg(target);
                return result;
            }
            if (occupied.contains(target))
                continue; // that file has not been renamed away yet

            result.order.append(index);
            occupied.remove(plan.currentNames.at(index));
            remaining.removeAt(k);
            progressed = true;
            break;
        }

        if (!progressed) {
            // Every remaining file's target is another remaining file's name,
            // so the batch would swap names instead of renaming files.
            result.ok = false;
            result.reason = QStringLiteral("Renaming would swap names between files.");
            return result;
        }
    }

    return result;
}

Outcome run(const QStringList &sourceUris, const Plan &plan, const Check &check,
            const RenameFn &rename)
{
    Outcome result;
    if (!check.ok) {
        result.error = check.reason;
        return result;
    }
    if (sourceUris.size() != plan.newNames.size()) {
        result.error = QStringLiteral("the rename plan does not match the selection.");
        return result;
    }

    QVector<int> done;
    QVector<QString> newUris;
    for (const int index : check.order) {
        QString error;
        QString newUri;
        if (!rename(sourceUris.at(index), plan.newNames.at(index), &newUri, &error)) {
            // Put the earlier renames back, newest first, so a failure does
            // not leave the folder half renamed.
            int undone = 0;
            for (int k = done.size() - 1; k >= 0; --k) {
                const int previous = done.at(k);
                QString ignored;
                QString restored;
                if (rename(newUris.at(k), plan.currentNames.at(previous), &restored,
                            &ignored)) {
                    ++undone;
                }
            }

            result.renamed = 0;
            result.error = error.isEmpty() ? QStringLiteral("Could not rename a file.")
                                          : error;
            if (undone > 0) {
                result.error += QStringLiteral("\n%1 of %2 changes were undone.")
                                     .arg(undone)
                                     .arg(done.size());
            }
            return result;
        }
        done.append(index);
        newUris.append(newUri);
    }

    result.ok = true;
    result.renamed = done.size();
    return result;
}

} // namespace RenameBatch
