# A POSIX host compiler is sufficient; no Switch SDK or test framework required.
CXX ?= g++
CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra -pthread
ROOT := ..
OUT ?= /tmp/cyberfoil-lan-discovery-tests
.PHONY: test
test:
	$(CXX) $(CXXFLAGS) -Isave_data_stubs -I$(ROOT)/include save_data_policy_tests.cpp -o $(OUT)-save-data
	$(OUT)-save-data
	$(CXX) $(CXXFLAGS) -I$(ROOT)/include file_selection_tests.cpp -o $(OUT)-selection
	$(OUT)-selection
	$(CXX) $(CXXFLAGS) -I$(ROOT)/include ftp_listing_tests.cpp $(ROOT)/source/util/ftp_listing.cpp -o $(OUT)-ftp
	$(OUT)-ftp
	$(CXX) $(CXXFLAGS) -DAPP_VERSION=\"test\" -DFTP_LIBRARY_NO_NETWORK -I$(ROOT)/include ftp_library_tests.cpp $(ROOT)/source/util/ftp_library.cpp $(ROOT)/source/util/ftp_listing.cpp -o $(OUT)-ftp-library
	$(OUT)-ftp-library $(OUT)-ftp-library.txt
	$(CXX) $(CXXFLAGS) -I$(ROOT)/include ftp_transfer_tests.cpp $(ROOT)/source/util/ftp_transfer.cpp -o $(OUT)-ftp-transfer
	$(OUT)-ftp-transfer
	$(CXX) $(CXXFLAGS) -DAPP_VERSION=\"test\" -DFTP_LIBRARY_NO_NETWORK -I$(ROOT)/include ftp_titles_tests.cpp $(ROOT)/source/util/ftp_titles.cpp $(ROOT)/source/util/ftp_library.cpp $(ROOT)/source/util/ftp_listing.cpp -o $(OUT)-ftp-titles
	$(OUT)-ftp-titles
	$(CXX) $(CXXFLAGS) -DAPP_VERSION=\"test\" -DFTP_LIBRARY_NO_NETWORK -I$(ROOT)/include ftp_bundle_tests.cpp $(ROOT)/source/util/ftp_bundle.cpp $(ROOT)/source/util/ftp_titles.cpp $(ROOT)/source/util/ftp_library.cpp $(ROOT)/source/util/ftp_listing.cpp -o $(OUT)-ftp-bundle
	$(OUT)-ftp-bundle
	$(CXX) $(CXXFLAGS) -DAPP_VERSION=\"test\" -DFTP_LIBRARY_NO_NETWORK -I$(ROOT)/include ftp_localization_tests.cpp $(ROOT)/source/util/ftp_localization.cpp $(ROOT)/source/util/ftp_titles.cpp $(ROOT)/source/util/ftp_library.cpp $(ROOT)/source/util/ftp_listing.cpp -o $(OUT)-ftp-localization
	$(OUT)-ftp-localization
	$(CXX) $(CXXFLAGS) -I$(ROOT)/include mod_store_tests.cpp $(ROOT)/source/util/mod_store.cpp -o $(OUT)-mod-store
	$(OUT)-mod-store $(OUT)-mod-store.txt
	$(CXX) $(CXXFLAGS) -I$(ROOT)/include dev_remote_tests.cpp $(ROOT)/source/util/dev_remote_server.cpp -o $(OUT)-dev-remote
	$(OUT)-dev-remote $(OUT)-dev-remote.txt
	$(CXX) $(CXXFLAGS) -I$(ROOT)/include grid_position_tests.cpp -o $(OUT)-grid
	$(OUT)-grid
	$(CXX) $(CXXFLAGS) -I$(ROOT)/include ui_dispatcher_tests.cpp -o $(OUT)-ui
	$(OUT)-ui
	$(CXX) $(CXXFLAGS) -DAPP_VERSION=\"test\" -DFTP_LIBRARY_NO_NETWORK -I$(ROOT)/include ftp_queue_tests.cpp $(ROOT)/source/util/ftp_queue.cpp $(ROOT)/source/util/ftp_library.cpp $(ROOT)/source/util/ftp_listing.cpp -o $(OUT)-ftp-queue
	$(OUT)-ftp-queue
	$(CXX) $(CXXFLAGS) -I$(ROOT)/include app_release_tests.cpp $(ROOT)/source/util/app_release.cpp -o $(OUT)-app-release
	$(OUT)-app-release
	$(CXX) $(CXXFLAGS) -I$(ROOT)/include file_contents_tests.cpp -o $(OUT)-contents
	$(OUT)-contents
	$(CXX) $(CXXFLAGS) -I$(ROOT)/include install_queue_tests.cpp -o $(OUT)-queue
	$(OUT)-queue
	$(CXX) $(CXXFLAGS) -I$(ROOT)/include lan_discovery_tests.cpp $(ROOT)/source/util/lan_discovery.cpp $(ROOT)/source/util/lan_discovery_scan.cpp -o $(OUT)
	$(OUT)
	$(CXX) $(CXXFLAGS) -DAPP_VERSION=\"test\" -I$(ROOT)/include remote_connection_tests.cpp $(ROOT)/source/util/config.cpp -o $(OUT)-remote
	$(OUT)-remote
	@# The theme loader needs host SDL2 and SDL2_image; skip rather than fail without them.
	@if pkg-config --exists sdl2 SDL2_image; then \
		$(CXX) $(CXXFLAGS) -Itheme_stubs -I$(ROOT)/include theme_tests.cpp -o $(OUT)-theme $$(pkg-config --cflags --libs sdl2 SDL2_image) && $(OUT)-theme; \
	else echo "theme tests skipped: install SDL2 and SDL2_image development packages"; fi
