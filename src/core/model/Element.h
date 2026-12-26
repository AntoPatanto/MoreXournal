/*
 * Xournal++
 *
 * An element on the Document
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <atomic>  // for atomic
#include <cstddef>  // for ptrdiff_t
#include <memory>   // for unique_ptr
#include <vector>   // for vector

#include <gdk/gdk.h>  // for GdkRectangle

#include "util/Color.h"                     // for Color
#include "util/Rectangle.h"                 // for Rectangle
#include "util/serializing/Serializable.h"  // for Serializable

class ObjectInputStream;
class ObjectOutputStream;

namespace xoj::util {
template <class T>
struct Point;
};

enum ElementType { ELEMENT_STROKE = 1, ELEMENT_IMAGE, ELEMENT_TEXIMAGE, ELEMENT_TEXT, ELEMENT_LINK };

class ShapeContainer {
public:
    virtual bool contains(double x, double y) const = 0;

    virtual ~ShapeContainer() = default;
};

class Element;
using ElementPtr = std::unique_ptr<Element>;

class Element: public Serializable {
protected:
    Element(ElementType type);
    Element(const Element& o);
    Element& operator=(const Element& o);
    Element(Element&&) = default;
    Element& operator=(Element&&) = default;

public:
    ~Element() override = default;

    using Index = std::ptrdiff_t;
    static constexpr auto InvalidIndex = static_cast<Index>(-1);

public:
    ElementType getType() const;

    virtual const xoj::util::Point<double>& getOrigin() const = 0;

    virtual void move(double dx, double dy) = 0;
    virtual void scale(double x0, double y0, double fx, double fy, double rotation, bool restoreLineWidth) = 0;
    virtual void rotate(double x0, double y0, double th) = 0;

    void setColor(Color color);
    Color getColor() const;

    const xoj::util::Rectangle<double>& getSnappedBounds() const;

    const xoj::util::Rectangle<double>& getBoundingBox() const;

    /// Returns true if the element's bounding box intersects the given rectangle, in Page coordinates
    bool intersectsArea(double x, double y, double width, double height) const;
    /// Returns the distance between the element "as drawn" and the point (x,y), in Page coordinates
    virtual double distanceTo(double x, double y) const = 0;
    bool hasBoundingBoxContaining(double x, double y) const;

    virtual bool isInSelection(ShapeContainer* container) const = 0;
    /**
     * Take 1:1 copy of this element
     */
    virtual auto clone() const -> ElementPtr = 0;

    void serialize(ObjectOutputStream& out) const override;
    void readSerialized(ObjectInputStream& in) override;

private:
protected:
    virtual void calcSize() const = 0;

    /// Fill the size cache if needed. The render threads and the main thread may do this at the same time.
    void ensureSizeCalculated() const;

    /**
     * Copy the size cache if it is filled. Otherwise another thread may be filling it right now, so it must not be
     * read: this element computes its size itself.
     */
    void copySizeFrom(const Element& o);

protected:
    /**
     * An atomic bool that is copied by value along with its element.
     * It is written after the values it announces, and has to be read (or copied) before them.
     */
    class SizeFlag {
    public:
        SizeFlag() = default;
        SizeFlag(const SizeFlag& o): value(o.value.load()) {}
        SizeFlag& operator=(const SizeFlag& o) { return *this = o.value.load(); }
        SizeFlag& operator=(bool b) {
            value.store(b);
            return *this;
        }
        operator bool() const { return value.load(); }

    private:
        std::atomic<bool> value = false;
    };

    /// Whether the size has been calculated or not
    mutable SizeFlag sizeCalculated;

    /// Rectangular area containing the element as drawn
    mutable xoj::util::Rectangle<double> boundingBox{};

    /// The position and dimensions on the screen used for snapping
    mutable xoj::util::Rectangle<double> snappedBounds{};

private:
    /// Type of this element
    ElementType type;

    /// The color in RGB format
    Color color{0U};
};

namespace xoj {

auto refElementContainer(const std::vector<ElementPtr>& elements) -> std::vector<Element*>;

}  // namespace xoj
