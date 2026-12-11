#ifndef SNAPTRAY_IMAGEBLUR_H
#define SNAPTRAY_IMAGEBLUR_H

#include <QImage>
#include <QVector>

namespace SnapTray {

/**
 * @brief Blurs a 32-bit image in place with a Gaussian kernel.
 *
 * Follows OpenCV's cv::GaussianBlur(src, dst, cv::Size(0, 0), sigma) for
 * 8-bit images: the kernel spans cvRound(sigma * 6 + 1) | 1 taps, its weights
 * come from getGaussianKernel(), and borders use BORDER_REFLECT_101. The
 * separable passes run in 14-bit fixed point and stay within one level of an
 * exact Gaussian. OpenCV quantizes its 8-bit kernel more coarsely, so the two
 * can differ by a few levels at large sigma.
 *
 * All four channels are blurred alike, so an opaque Format_RGB32 image stays
 * opaque and premultiplied pixels stay valid.
 *
 * @param image Format_RGB32, Format_ARGB32 or Format_ARGB32_Premultiplied
 * @param sigma Standard deviation in pixels; zero or less leaves the image unchanged
 */
void gaussianBlur(QImage& image, double sigma);

// The normalized kernel gaussianBlur() uses: an odd number of weights summing to 1.
QVector<double> gaussianKernel(double sigma);

}  // namespace SnapTray

#endif // SNAPTRAY_IMAGEBLUR_H
