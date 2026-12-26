/*
 * Xournal++
 *
 * Image export implementation
 *
 * @author Xournal++ Team
 * https://github.com/xournalpp/xournalpp
 *
 * @license GNU GPLv2 or later
 */

#pragma once

#include <cstddef>  // for size_t
#include <cstdint>  // for uint8_t
#include <string>   // for string
#include <vector>   // for vector

#include <cairo.h>  // for cairo_surface_t, cairo_t

#include "control/jobs/ExportParameters.h"
#include "model/PageRef.h"      // for ConstPageRef
#include "util/ElementRange.h"  // for PageRangeVector, LayerRangeVector
#include "util/raii/CairoWrappers.h"  // for CairoSurfaceSPtr

#include "BaseExportJob.h"  // for ExportBackgroundType, EXPORT_BACKGROUND_ALL
#include "filesystem.h"     // for path

class Document;
class Element;
class ProgressListener;
class DocumentView;

/**
 * @brief A class handling export as images
 */
class ImageExport {
public:
    ImageExport(Document* doc, fs::path file, ExportFormat format, ExportBackgroundType exportBackground,
                const PageRangeVector& exportRange);
    virtual ~ImageExport();

public:
    /**
     * @brief Get the last error message
     * @return The last error message to show to the user
     */
    std::string getLastErrorMsg() const;

    /**
     * @brief Create one Graphics file per page
     * @param stateListener A listener to track the progress
     */
    void exportGraphics(ProgressListener* stateListener);

    /**
     * @brief Set a quality level for PNG exports
     * @param qParam A quality parameter for the export
     */
    void setQualityParameter(RasterImageQualityParameter qParam);

    /**
     * @brief Set a quality level for PNG exports
     * @param criterion A quality criterion for the export
     * @param value The target value of this criterion
     */
    void setQualityParameter(ExportQualityCriterion criterion, int value);

    /**
     * @brief Select layers to export by parsing str
     * @param str A string parsed to get a list of layers
     */
    void setLayerRange(const char* str);

    /**
     * @brief Render a single page to memory, scaling so max(width, height) == maxSizePx.
     * Takes a shared lock on doc. Returns an empty pointer on errors.
     * @param floating Elements to draw on top of the page, such as those of a selection, which are not on their layer
     */
    static xoj::util::CairoSurfaceSPtr renderPageToSurface(Document* doc, size_t pageId, int maxSizePx,
                                                           ExportBackgroundType exportBackground,
                                                           const std::vector<const Element*>& floating,
                                                           std::string& outError);

    /// Compress an image to PNG bytes in memory. Needs neither the document nor GTK, so any thread can do it.
    static bool surfaceToPngBytes(cairo_surface_t* surface, std::vector<uint8_t>& outPng);

private:
    /**
     * @brief Create Cairo surface for a given page
     * @param width the width of the page being exported
     * @param height the height of the page being exported
     * @param id the id of the page being exported
     * @param zoomRatio the zoom ratio for PNG exports with fixed DPI
     *
     * @return the zoom ratio of the current page if the export type is PNG, 0.0 otherwise
     *          The return value may differ from that of the parameter zoomRatio
     *          if the export has fixed page width or height (in pixels)
     */
    double createSurface(double width, double height, size_t id, double zoomRatio);

    /**
     * Free / store the surface
     */
    bool freeSurface(size_t id);

    /**
     * @brief Get a filename with a (page) number appended
     * @param no The appended number. If no==-1, does not append anything.
     * e.g. .../export-2.png, if the no is -1, return .../export.png
     *
     * @return The filename
     */
    fs::path getFilenameWithNumber(size_t no) const;

    /**
     * @brief Export a single PNG/SVG page
     * @param page The page being exported
     * @param id The number of the page being exported
     * @param zoomRatio The zoom ratio for PNG exports with fixed DPI
     * @param format The format of the exported image
     * @param view A DocumentView for drawing the page
     */
    void exportImagePage(const ConstPageRef& page, size_t id, double zoomRatio, ExportFormat format,
                         DocumentView& view);

    static constexpr size_t SINGLE_PAGE = size_t(-1);

public:
    /**
     * Document to export
     */
    Document* doc = nullptr;

    /**
     * Filename for export
     */
    fs::path file;

    /**
     * Export graphics format
     */
    ExportFormat format = EXPORT_GRAPHICS_UNDEFINED;

    /**
     * Do not export the Background
     */
    ExportBackgroundType exportBackground = EXPORT_BACKGROUND_ALL;

    /**
     * The range to export
     */
    const PageRangeVector& exportRange;

    /**
     * @brief A pointer to a range of layers to export (the same for every exported pages)
     */
    std::unique_ptr<LayerRangeVector> layerRange;

    /**
     * @brief The export quality parameters, used if format==EXPORT_GRAPHICS_PNG
     */
    RasterImageQualityParameter qualityParameter = RasterImageQualityParameter();

    /**
     * Export surface
     */
    cairo_surface_t* surface = nullptr;

    /**
     * Cairo context
     */
    cairo_t* cr = nullptr;

    /**
     * The last error message to show to the user
     */
    std::string lastError;
};
