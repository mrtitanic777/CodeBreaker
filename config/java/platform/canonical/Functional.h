#ifndef FUNCTIONAL_H
#define FUNCTIONAL_H
#include "JavaRT.h"
#include "Runnable.h"
// java.util.function: each interface is an abstract class with its one method. A generic one is a template over its type
// arguments as the converter writes them (Function<Integer, String> is Function<int, JavaString>: a boxed type is its primitive).
// A lambda or a method reference is a class of its own deriving from one of these, written where it is made; the value is a
// pointer to it, as every Java reference is. `class`, not struct, so they agree with the emitter's forward declarations.
template<class T, class R> class Function {
public:
	virtual ~Function() {}
	virtual R apply(T t) = 0;
};
template<class T, class U, class R> class BiFunction {
public:
	virtual ~BiFunction() {}
	virtual R apply(T t, U u) = 0;
};
template<class T> class UnaryOperator : public Function<T, T> {
};
template<class T> class BinaryOperator : public BiFunction<T, T, T> {
};
template<class T> class Supplier {
public:
	virtual ~Supplier() {}
	virtual T get() = 0;
};
template<class T> class Consumer {
public:
	virtual ~Consumer() {}
	virtual void accept(T t) = 0;
};
template<class T, class U> class BiConsumer {
public:
	virtual ~BiConsumer() {}
	virtual void accept(T t, U u) = 0;
};
template<class T> class Predicate {
public:
	virtual ~Predicate() {}
	virtual bool test(T t) = 0;
};
template<class T, class U> class BiPredicate {
public:
	virtual ~BiPredicate() {}
	virtual bool test(T t, U u) = 0;
};
template<class R> class IntFunction {
public:
	virtual ~IntFunction() {}
	virtual R apply(int value) = 0;
};
template<class T> class ToIntFunction {
public:
	virtual ~ToIntFunction() {}
	virtual int applyAsInt(T value) = 0;
};
class IntUnaryOperator {
public:
	virtual ~IntUnaryOperator() {}
	virtual int applyAsInt(int operand) = 0;
};
class IntBinaryOperator {
public:
	virtual ~IntBinaryOperator() {}
	virtual int applyAsInt(int left, int right) = 0;
};
class IntPredicate {
public:
	virtual ~IntPredicate() {}
	virtual bool test(int value) = 0;
};
class IntSupplier {
public:
	virtual ~IntSupplier() {}
	virtual int getAsInt() = 0;
};
class IntConsumer {
public:
	virtual ~IntConsumer() {}
	virtual void accept(int value) = 0;
};
#endif // FUNCTIONAL_H
