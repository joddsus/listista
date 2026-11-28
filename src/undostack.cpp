#include "undostack.h"

namespace UndoStack {

Stack::Stack(int maxSize)
    : m_maxSize(maxSize > 0 ? maxSize : 64)
{
}

void Stack::trim(QList<Entry> *entries) const
{
    while (entries->size() > m_maxSize)
        entries->removeFirst();
}

void Stack::push(const Entry &entry)
{
    if (!entry.undoable)
        return;
    m_entries.append(entry);
    trim(&m_entries);
    // A new operation forks the history: whatever could have been redone no
    // longer applies to the tree the user is looking at.
    m_redo.clear();
}

void Stack::pushBack(const Entry &entry)
{
    if (!entry.undoable)
        return;
    m_entries.append(entry);
    trim(&m_entries);
}

bool Stack::canUndo() const
{
    return !m_entries.isEmpty();
}

Entry Stack::pop()
{
    if (m_entries.isEmpty())
        return Entry();
    Entry entry = m_entries.takeLast();
    return entry;
}

void Stack::pushRedo(const Entry &entry)
{
    if (!entry.undoable)
        return;
    m_redo.append(entry);
    trim(&m_redo);
}

bool Stack::canRedo() const
{
    return !m_redo.isEmpty();
}

bool Stack::peekRedo(Entry *entry) const
{
    if (!entry || m_redo.isEmpty())
        return false;
    *entry = m_redo.last();
    return true;
}

Entry Stack::popRedo()
{
    if (m_redo.isEmpty())
        return Entry();
    return m_redo.takeLast();
}

void Stack::clearRedo()
{
    m_redo.clear();
}

int Stack::redoSize() const
{
    return m_redo.size();
}

void Stack::clear()
{
    m_entries.clear();
    m_redo.clear();
}

int Stack::size() const
{
    return m_entries.size();
}

int Stack::maxSize() const
{
    return m_maxSize;
}

void Stack::setMaxSize(int size)
{
    if (size <= 0)
        return;
    m_maxSize = size;
    trim(&m_entries);
    trim(&m_redo);
}

bool Stack::peek(Entry *entry) const
{
    if (!entry || m_entries.isEmpty())
        return false;
    *entry = m_entries.last();
    return true;
}

} // namespace UndoStack
