#pragma once
#include "ICommand.h"
#include "RevPadUI.h"

class CCmdCodeReview : public ICommand
{
public:
    explicit CCmdCodeReview(void* obj, UINT command = cmdCodeReview) : ICommand(obj), id(command) {}
    UINT GetCmdId() override { return id; }
    bool Execute() override;
private:
    UINT id;
};
