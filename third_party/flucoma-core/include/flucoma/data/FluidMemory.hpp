#pragma once

#include "FluidIndex.hpp"
#include <Eigen/Core>
// Thru offline allocator adapter. Algorithms remain upstream FluCoMa code.
// This build never executes these allocators from the audio callback.
#include <vector>
#include <deque>
#include <queue>
#include <string>
namespace fluid {
struct Allocator {};
using FallbackAllocator = Allocator;
namespace rt {
template<class T> struct OfflineAllocator : std::allocator<T> {
  using value_type=T;
  OfflineAllocator() noexcept = default;
  OfflineAllocator(Allocator&) noexcept {}
  template<class U> OfflineAllocator(const OfflineAllocator<U>&) noexcept {}
  template<class U> struct rebind {using other=OfflineAllocator<U>;};
};
template<class T> using vector=std::vector<T,OfflineAllocator<T>>;
template<class T> using deque=std::deque<T,OfflineAllocator<T>>;
template<class T> using queue=std::queue<T,deque<T>>;
using string=std::basic_string<char,std::char_traits<char>,OfflineAllocator<char>>;
}
inline Allocator& FluidDefaultAllocator()
{
  static FallbackAllocator def;
  return def;
}

using ArrayXMap = Eigen::Map<Eigen::ArrayXd>;
using ArrayXXMap = Eigen::Map<Eigen::ArrayXXd>;
using ArrayXcMap = Eigen::Map<Eigen::ArrayXcd>;
using ArrayXXcMap = Eigen::Map<Eigen::ArrayXXcd>;

template <typename EigenType>
class ScopedEigenMap : public Eigen::Map<EigenType>
{
protected:
  using Eigen::Map<EigenType>::m_data;

public:
  using Scalar = typename EigenType::Scalar;
  
  template <typename Derived>
  ScopedEigenMap(const Eigen::EigenBase<Derived>& expr, Allocator& alloc):
    ScopedEigenMap(expr.rows() * expr.cols(), alloc)
  {
    *this = expr;
  }

  template <typename Derived,size_t N = Derived::NumDimensions>
  ScopedEigenMap(const Eigen::MatrixBase<Derived>& expr, Allocator& alloc,std::enable_if_t<N==1,void*> = 0)
      : ScopedEigenMap(expr.rows() * expr.cols(), alloc)
  {
    (*this).noalias() = expr;
  }
  
  template <typename Derived,size_t N = Derived::NumDimensions>
  ScopedEigenMap(const Eigen::MatrixBase<Derived>& expr, Allocator& alloc,std::enable_if_t<N==2,void*> = 0)
      : ScopedEigenMap(expr.rows(), expr.cols(), alloc)
  {
    (*this).noalias() = expr;
  }

  ScopedEigenMap(index size, Allocator& alloc)
      : Eigen::Map<EigenType>(nullptr, size),
        mStorage(asUnsigned(size), alloc)
  {
    this->m_data = mStorage.data();
  }

  ScopedEigenMap(index rows, index cols, Allocator& alloc)
      : Eigen::Map<EigenType>(nullptr, rows, cols),
        mStorage(asUnsigned(rows * cols), alloc)
  {
    this->m_data = mStorage.data();
  }

  ScopedEigenMap(ScopedEigenMap&& other) noexcept
      : Eigen::Map<EigenType>{std::move(other)},
        mStorage(std::move(other.mStorage))
  {
    this->m_data = mStorage.data();
  }

  ScopedEigenMap(const ScopedEigenMap& other)
      : Eigen::Map<EigenType>(other),
        mStorage(other.mStorage)
  {
    this->m_data = mStorage.data();
  }

  ScopedEigenMap& operator=(const ScopedEigenMap& other)
  {
    Eigen::Map<EigenType>::operator=(other);
    mStorage = other.mStorage;
    return *this;
  }

  ScopedEigenMap& operator=(ScopedEigenMap&& other) noexcept
  {
    using std::swap;
    swap(mStorage, other.mStorage);
    this->m_data = mStorage.data();
    if constexpr (Eigen::Map<EigenType>::NumDimensions == 1)
      new (static_cast<Eigen::Map<EigenType>*>(this))
          Eigen::Map<EigenType>{mStorage.data(), other.rows()};
    else
      new (static_cast<Eigen::Map<EigenType>*>(this))
          Eigen::Map<EigenType>{mStorage.data(), other.rows(), other.cols()};
    return *this;
  }


  using Eigen::Map<EigenType>::operator=;

private:
  rt::vector<Scalar> mStorage;
};

} // namespace fluid
