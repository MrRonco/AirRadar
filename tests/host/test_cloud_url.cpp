// Host tests for logic/cloud_url: the cloud fallback's point query. Every
// expected value is worked out by hand in the comment beside it, not read
// back from the code (rule 27).
#include <math.h>
#include <string.h>
#include "minitest.h"
#include "config.h"
#include "logic/cloud_url.h"

// The provider is a pin: airplanes.live began refusing every keyless
// request with 403 ("Please contact us"), which left the fallback silent.
TEST(cloud_api_is_adsb_lol_point_query) {
  CHECK_EQ((const char*)AR_CLOUD_API, "https://api.adsb.lol/v2/point/");
}

// 100 km / 1.852 = 53.996 -> 54 NM (rounded up, never down).
// 50 km -> 26.998 -> 27. 1.852 km is exactly 1 NM -> 1.
TEST(cloud_radius_rounds_up_to_cover_the_range) {
  CHECK_EQ(cloudRadiusNm(100.0f, 250), 54);
  CHECK_EQ(cloudRadiusNm(50.0f, 250), 27);
  CHECK_EQ(cloudRadiusNm(1.852f, 250), 1);
  CHECK_EQ(cloudRadiusNm(1.9f, 250), 2);
}

// 500 km -> 269.98 NM, capped at 250. Nothing at or below 0 is a radius.
TEST(cloud_radius_is_capped_and_floored) {
  CHECK_EQ(cloudRadiusNm(500.0f, 250), 250);
  CHECK_EQ(cloudRadiusNm(463.0f, 250), 250);   // 250.0 exactly
  CHECK_EQ(cloudRadiusNm(0.0f, 250), 1);
  CHECK_EQ(cloudRadiusNm(-5.0f, 250), 1);
  CHECK_EQ(cloudRadiusNm(NAN, 250), 1);
  CHECK_EQ(cloudRadiusNm(INFINITY, 250), 250);
}

// Synthetic coordinates (Heathrow's published reference point), 4 decimals.
TEST(cloud_url_formats_lat_lon_radius) {
  char url[kCloudUrlBytes];
  CHECK(cloudPointUrl(url, sizeof(url), AR_CLOUD_API, 51.4700, -0.4543, 100.0f,
                      AR_CLOUD_RADIUS_NM_CAP));
  CHECK_EQ((const char*)url, "https://api.adsb.lol/v2/point/51.4700/-0.4543/54");
}

// The longest point the globe allows, at the cap, must fit the buffer the
// feeder uses: "-90.0000/-180.0000/250" is 22 characters after the base.
TEST(cloud_url_worst_case_fits_the_feeder_buffer) {
  char url[kCloudUrlBytes];
  CHECK(cloudPointUrl(url, sizeof(url), AR_CLOUD_API, -90.0, -180.0, 1e6f,
                      AR_CLOUD_RADIUS_NM_CAP));
  CHECK_EQ((const char*)url, "https://api.adsb.lol/v2/point/-90.0000/-180.0000/250");
}

TEST(cloud_url_refuses_what_it_cannot_hold) {
  char url[40];
  memset(url, 'x', sizeof(url));
  CHECK(!cloudPointUrl(url, sizeof(url), AR_CLOUD_API, 51.47, -0.45, 100.0f, 250));
  CHECK_EQ((const char*)url, "");
  char one[1] = {'x'};
  CHECK(!cloudPointUrl(one, sizeof(one), AR_CLOUD_API, 51.47, -0.45, 100.0f, 250));
  CHECK_EQ(one[0], '\0');
  CHECK(!cloudPointUrl(nullptr, 0, AR_CLOUD_API, 51.47, -0.45, 100.0f, 250));
  char big[kCloudUrlBytes];
  CHECK(!cloudPointUrl(big, sizeof(big), nullptr, 51.47, -0.45, 100.0f, 250));
}

// Off the globe, or not a number, is a config fault: never a fetch.
TEST(cloud_url_refuses_points_off_the_globe) {
  char url[kCloudUrlBytes];
  CHECK(!cloudPointUrl(url, sizeof(url), AR_CLOUD_API, 90.5, 0.5, 100.0f, 250));
  CHECK(!cloudPointUrl(url, sizeof(url), AR_CLOUD_API, -90.5, 0.5, 100.0f, 250));
  CHECK(!cloudPointUrl(url, sizeof(url), AR_CLOUD_API, 10.0, 180.5, 100.0f, 250));
  CHECK(!cloudPointUrl(url, sizeof(url), AR_CLOUD_API, 10.0, -180.5, 100.0f, 250));
  CHECK(!cloudPointUrl(url, sizeof(url), AR_CLOUD_API, NAN, 0.5, 100.0f, 250));
  CHECK(!cloudPointUrl(url, sizeof(url), AR_CLOUD_API, 10.0, INFINITY, 100.0f, 250));
  CHECK_EQ((const char*)url, "");
  CHECK(cloudPointUrl(url, sizeof(url), AR_CLOUD_API, 90.0, 180.0, 100.0f, 250));
}

// Review L5: the fit test is exact. "https://api.adsb.lol/v2/point/" is 30
// characters and "51.4700/-0.4543/54" 18, so the URL is 48 characters and
// needs 49 bytes with its terminator: 49 fits, 48 must be refused, never
// returned truncated as if it were valid.
TEST(cloud_url_fit_is_exact_at_the_terminator) {
  char url[49];
  CHECK(cloudPointUrl(url, 49, AR_CLOUD_API, 51.4700, -0.4543, 100.0f, 250));
  CHECK_EQ(strlen(url), (size_t)48);
  CHECK(!cloudPointUrl(url, 48, AR_CLOUD_API, 51.4700, -0.4543, 100.0f, 250));
  CHECK_EQ((const char*)url, "");
}
