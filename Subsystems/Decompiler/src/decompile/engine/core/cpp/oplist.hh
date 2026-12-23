/* ###
 * CodeBreaker's own file in its fork of the decompiler core (docs/design/decompiler-fork.md, C28).
 */
/// \file oplist.hh
/// \brief The lists of PcodeOps: a Varnode's readers, a basic block's operations, the live and the dead ones

#ifndef __OPLIST_HH__
#define __OPLIST_HH__

#include <cstddef>
#include <iterator>
#include <list>

namespace ghidra {

class PcodeOp;

/// \brief A doubly linked list as std::list is, whose end lies in the list itself
///
/// Every Varnode has one of these, most of them with one entry or none. Microsoft's std::list allocates its end as a
/// node of its own: one more block for each Varnode made, and one more place in memory to go to for each look at its
/// readers. The operations and which iterators stay valid are those of std::list.
template<typename T>
class linkedlist {
  struct Link {
    Link *next;
    Link *prev;
  };
  struct Node : Link {
    T value;
    explicit Node(const T &v) : value(v) {}
  };
  mutable Link ends;		///< Before the first entry, after the last
  static void join(Link *a,Link *b) { a->next = b; b->prev = a; }
  void reset(void) { ends.next = &ends; ends.prev = &ends; }
public:
  typedef T value_type;
  template<typename V>
  class iterate {
    friend class linkedlist;
    template<typename> friend class iterate;
    Link *at;
    explicit iterate(Link *l) : at(l) {}
  public:
    typedef std::bidirectional_iterator_tag iterator_category;
    typedef T value_type;
    typedef std::ptrdiff_t difference_type;
    typedef V *pointer;
    typedef V &reference;
    iterate(void) : at(nullptr) {}
    iterate(const iterate &) = default;
    iterate &operator=(const iterate &) = default;
    operator iterate<const T>(void) const { return iterate<const T>(at); }
    reference operator*(void) const { return static_cast<Node *>(at)->value; }
    pointer operator->(void) const { return &static_cast<Node *>(at)->value; }
    iterate &operator++(void) { at = at->next; return *this; }
    iterate &operator--(void) { at = at->prev; return *this; }
    iterate operator++(int) { iterate res(*this); at = at->next; return res; }
    iterate operator--(int) { iterate res(*this); at = at->prev; return res; }
    friend bool operator==(const iterate &a,const iterate &b) { return a.at == b.at; }
    friend bool operator!=(const iterate &a,const iterate &b) { return a.at != b.at; }
  };
  typedef iterate<T> iterator;
  typedef iterate<const T> const_iterator;
  typedef std::reverse_iterator<iterator> reverse_iterator;
  typedef std::reverse_iterator<const_iterator> const_reverse_iterator;

  linkedlist(void) { reset(); }
  linkedlist(const linkedlist &) = delete;
  linkedlist &operator=(const linkedlist &) = delete;
  ~linkedlist(void) { clear(); }

  bool empty(void) const { return ends.next == &ends; }
  std::size_t size(void) const {	///< (counted by a walk)
    std::size_t n = 0;
    for(const Link *l=ends.next;l!=&ends;l=l->next) n += 1;
    return n;
  }
  iterator begin(void) { return iterator(ends.next); }
  iterator end(void) { return iterator(&ends); }
  const_iterator begin(void) const { return const_iterator(ends.next); }
  const_iterator end(void) const { return const_iterator(&ends); }
  reverse_iterator rbegin(void) { return reverse_iterator(end()); }
  reverse_iterator rend(void) { return reverse_iterator(begin()); }
  const_reverse_iterator rbegin(void) const { return const_reverse_iterator(end()); }
  const_reverse_iterator rend(void) const { return const_reverse_iterator(begin()); }
  T &front(void) { return static_cast<Node *>(ends.next)->value; }
  T &back(void) { return static_cast<Node *>(ends.prev)->value; }
  const T &front(void) const { return static_cast<Node *>(ends.next)->value; }
  const T &back(void) const { return static_cast<Node *>(ends.prev)->value; }

  iterator insert(const_iterator before,const T &v) {
    Node *n = new Node(v);
    join(before.at->prev,n);
    join(n,before.at);
    return iterator(n);
  }
  iterator erase(const_iterator pos) {
    Link *after = pos.at->next;
    join(pos.at->prev,after);
    delete static_cast<Node *>(pos.at);
    return iterator(after);
  }
  void push_back(const T &v) { insert(end(),v); }
  void push_front(const T &v) { insert(begin(),v); }
  void clear(void) {
    for(Link *l=ends.next;l!=&ends;) {
      Link *after = l->next;
      delete static_cast<Node *>(l);
      l = after;
    }
    reset();
  }
  /// Move the entries from \b first up to \b last (of this list or another) before \b before (the first or the one after
  /// the last of them: nothing to do)
  void splice(const_iterator before,linkedlist &,const_iterator first,const_iterator last) {
    if (first == last || before == last || before == first) return;
    Link *tail = last.at->prev;
    join(first.at->prev,last.at);
    join(before.at->prev,first.at);
    join(tail,before.at);
  }
};

/// \brief Which list `list<T>` is in the core: std::list, except for PcodeOps
template<typename T> struct listof { typedef std::list<T> type; };
template<> struct listof<PcodeOp *> { typedef linkedlist<PcodeOp *> type; };
template<typename T> using list = typename listof<T>::type;

} // End ghidra namespace
#endif
